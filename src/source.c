#include "myne_internal.h"

static pthread_mutex_t translation_lock = PTHREAD_MUTEX_INITIALIZER;


/* Identify the declaration immediately following a Lean doc comment. */
static int lean_kind(const char *s, size_t n) {
    size_t i = 0, end;
    for (;;) {
        while (i < n && isspace((unsigned char)s[i])) {
            i++;
        }
        if (i + 1 < n && (s[i] == '-' || s[i] == '/') && s[i + 1] == '-') {
            i = lean_skip_non_doc(s, n, i);
            continue;
        }
        if (i + 1 < n && s[i] == '@' && s[i + 1] == '[') {
            i += 2;
            int depth = 1;
            while (i < n && depth) {
                if (s[i] == '[') {
                    depth++;
                } else if (s[i] == ']') {
                    depth--;
                }
                i++;
            }
            continue;
        }
        end = i;
        while (end < n && !isspace((unsigned char)s[end])) end++;
        if (end == n || !lean_modifier(s + i, end - i)) break;
        i = end;
    }
    int mapped = LEAN_CODE;
    size_t longest = 0;
    for (int j = 0; j < ndeclaration_maps; j++) {
        size_t len = strlen(declaration_maps[j].from);
        if (len > longest && i + len <= n &&
            !memcmp(s + i, declaration_maps[j].from, len) &&
            (i + len == n || isspace((unsigned char)s[i + len]))) {
            longest = len;
            mapped = declaration_maps[j].kind;
        }
    }
    if (longest) {
        return mapped;
    }
    return lean_declaration_kind(s + i, end - i);
}

static const char *lean_kind_name(int kind) {
    const char *names[] = {"code", "def", "lemma", "theorem", "corollary"};
    return names[kind];
}

static const char *lean_environment(int kind) {
    const char *names[] = {NULL, "definition", "lemma", "theorem", "corollary"};
    return names[kind];
}

typedef struct {
    Buf name, label, ref, nl, formula, proof, plain;
    int annotated, type;
    HumanReviewStatus statement_review, proof_review;
} LeanDoc;

static void lean_doc_free(LeanDoc *doc) {
    free(doc->name.s);
    free(doc->label.s);
    free(doc->ref.s);
    free(doc->nl.s);
    free(doc->formula.s);
    free(doc->proof.s);
    free(doc->plain.s);
    memset(doc, 0, sizeof(*doc));
}

static int is_review_tag(const char *tag, size_t len) {
    return (len == 15 && !memcmp(tag, "statementReview", 15)) ||
           (len == 11 && !memcmp(tag, "proofReview", 11));
}

static int lean_doc_tag(const char *s, size_t n, const char **tag, size_t *tag_len,
                        size_t *value_start) {
    size_t i = 0;
    while (i < n && (s[i] == ' ' || s[i] == '\t')) {
        i++;
    }
    if (i < n && s[i] == '*') {
        i++;
        if (i < n && s[i] == ' ') {
            i++;
        }
        while (i < n && (s[i] == ' ' || s[i] == '\t')) {
            i++;
        }
    }
    if (i >= n || s[i] != '@') {
        return 0;
    }
    size_t begin = ++i;
    while (i < n && isalpha((unsigned char)s[i])) {
        i++;
    }
    size_t len = i - begin;
    if (!((len == 4 && !memcmp(s + begin, "name", 4)) ||
          (len == 5 && !memcmp(s + begin, "label", 5)) ||
          (len == 3 && !memcmp(s + begin, "ref", 3)) ||
          (len == 2 && !memcmp(s + begin, "nl", 2)) ||
          (len == 7 && !memcmp(s + begin, "formula", 7)) ||
          (len == 5 && !memcmp(s + begin, "proof", 5)) ||
          (len == 4 && !memcmp(s + begin, "type", 4)) ||
          (len == 7 && !memcmp(s + begin, "capture", 7)) ||
          is_review_tag(s + begin, len))) {
        return 0;
    }
    if ((len == 3 || is_review_tag(s + begin, len)) && i < n &&
        !isspace((unsigned char)s[i]) && s[i] != ':') {
        return 0;
    }
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == ':')) {
        i++;
    }
    *tag = s + begin;
    *tag_len = len;
    *value_start = i;
    return 1;
}

static void lean_doc_append(Buf *b, const char *s, size_t n) {
    while (n && isspace((unsigned char)*s)) {
        s++;
        n--;
    }
    while (n && isspace((unsigned char)s[n - 1])) {
        n--;
    }
    if (n) {
        if (b->n && b->s[b->n - 1] != '\n') {
            ch(b, '\n');
        }
        addn(b, s, n);
        ch(b, '\n');
    }
}

static size_t lean_doc_trimmed_len(const Buf *b) {
    size_t n = b->n;
    while (n && isspace((unsigned char)b->s[n - 1])) {
        n--;
    }
    return n;
}

static void lean_doc_review_status(HumanReviewStatus *status, const char *tag,
                                   const char *value, size_t len, const char *rel) {
    while (len && isspace((unsigned char)value[len - 1])) len--;
    if (*status != REVIEW_NOT_RECORDED) {
        die("%s: duplicate @%s annotation", rel, tag);
    } else if (len == sizeof("pending") - 1 && !memcmp(value, "pending", len)) {
        *status = REVIEW_PENDING;
    } else if (len == sizeof("reviewed") - 1 && !memcmp(value, "reviewed", len)) {
        *status = REVIEW_REVIEWED;
    } else if (len == sizeof("changes-requested") - 1 && !memcmp(value, "changes-requested", len)) {
        *status = REVIEW_CHANGES_REQUESTED;
    } else {
        die("%s: @%s must be pending, reviewed, or changes-requested", rel, tag);
    }
}

/* A backtick span contains literal text, including any TeX commands. */
static size_t inline_code_close(const char *s, size_t n, size_t i, size_t *ticks) {
    size_t start = i;
    while (i < n && s[i] == '`') i++;
    *ticks = i - start;
    while (i < n && s[i] != '\n') {
        if (s[i] != '`') {
            i++;
            continue;
        }
        start = i;
        while (i < n && s[i] == '`') i++;
        if (i - start == *ticks) return start;
    }
    return n;
}

/* Check just this @ref, even when the statement or proof also cites a work. */
static void check_doc_ref(const File *file, const char *tag, const char *end) {
    size_t n = (size_t)(end - tag);
    for (size_t i = 0; i < n; i++) {
        if (tag[i] == '%' && !tex_is_escaped(tag, i)) {
            while (i < n && tag[i] != '\n') i++;
            continue;
        }
        if (tag[i] == '`') {
            size_t ticks, close = inline_code_close(tag, n, i, &ticks);
            i = (close < n ? close : i) + ticks - 1;
            continue;
        }
        size_t after;
        if (tag[i] == '\\' && tex_citation_at(tag, n, i, &after, NULL)) return;
    }
    size_t line = 1;
    for (const char *p = file->data; p < tag; p++) line += *p == '\n';
    fprintf(stderr, "myne: warning: %s:%zu: @ref contains no citation (such as \\cite or \\citet)\n",
            file->rel, line);
}

static LeanDoc lean_doc_parse(const char *s, size_t n, const File *file, int warn_refs) {
    LeanDoc doc = {0};
    const char *rel = file ? file->rel : NULL;
    const char *ref_tag = NULL;
    Buf *field = &doc.plain;
    size_t i = 0;
    while (i < n) {
        size_t end = i;
        while (end < n && s[end] != '\n') {
            end++;
        }
        const char *tag = NULL;
        size_t tag_len = 0, value_start = 0;
        if (lean_doc_tag(s + i, end - i, &tag, &tag_len, &value_start)) {
            if (ref_tag) {
                check_doc_ref(file, ref_tag, s + i);
                ref_tag = NULL;
            }
            doc.annotated = 1;
            /* Metadata from imported hover comments does not apply to this document. */
            if (!rel && (is_review_tag(tag, tag_len) ||
                         (tag_len == 4 && !memcmp(tag, "type", 4)) ||
                         (tag_len == 5 && !memcmp(tag, "label", 5)))) {
                field = NULL;
            } else if (is_review_tag(tag, tag_len)) {
                int statement = tag_len == 15;
                lean_doc_review_status(statement ? &doc.statement_review : &doc.proof_review,
                                       statement ? "statementReview" : "proofReview",
                                       s + i + value_start, end - i - value_start, rel);
                field = NULL;
            } else if (tag_len == 4 && !memcmp(tag, "type", 4)) {
                const char *value = s + i + value_start;
                size_t value_len = end - i - value_start;
                while (value_len && isspace((unsigned char)value[value_len - 1])) {
                    value_len--;
                }
                if (doc.type) {
                    die("duplicate @type annotation");
                } else if (value_len == 3 && !memcmp(value, "def", 3)) {
                    doc.type = LEAN_DEF;
                } else if (value_len == 5 && !memcmp(value, "lemma", 5)) {
                    doc.type = LEAN_LEMMA;
                } else if (value_len == 7 && !memcmp(value, "theorem", 7)) {
                    doc.type = LEAN_THEOREM;
                } else if (value_len == 9 && !memcmp(value, "corollary", 9)) {
                    doc.type = LEAN_COROLLARY;
                } else {
                    die("@type must be def, theorem, lemma, or corollary");
                }
                field = NULL;
            } else if (tag_len == 7 && !memcmp(tag, "capture", 7)) {
                /* Already validated when matching markers. */
                field = NULL;
            } else if (tag_len == 4 || (tag_len == 5 && !memcmp(tag, "label", 5))) {
                field = tag_len == 4 ? &doc.name : &doc.label;
                if (rel && field->n) {
                    die("duplicate @%.*s annotation", (int)tag_len, tag);
                }
                lean_doc_append(field, s + i + value_start, end - i - value_start);
                /* A bare @name takes the next nonblank line as its title. */
                if (field != &doc.name || field->n) field = NULL;
            } else {
                if (tag_len == 3) {
                    field = &doc.ref;
                    if (warn_refs) ref_tag = tag;
                } else {
                    field = tag_len == 2 ? &doc.nl : tag_len == 7 ? &doc.formula : &doc.proof;
                }
                lean_doc_append(field, s + i + value_start, end - i - value_start);
            }
        } else {
            if (!field) {
                field = &doc.plain;
            }
            lean_doc_append(field, s + i, end - i);
            if (field == &doc.name && field->n) field = NULL;
        }
        i = end < n ? end + 1 : end;
    }
    if (ref_tag) check_doc_ref(file, ref_tag, s + n);
    return doc;
}

static int lean_doc_kind(const LeanDoc *doc, const char *code, size_t n) {
    int kind = lean_kind(code, n);
    if (doc->type) {
        return doc->type;
    }
    return kind == LEAN_CODE && doc->proof.n ? LEAN_THEOREM : kind;
}

static void lean_doc_validate_review(const LeanDoc *doc, int kind, const char *rel) {
    if (doc->statement_review && kind == LEAN_CODE) {
        die("%s: @statementReview requires a definition, lemma, theorem, or corollary block", rel);
    }
    if (doc->proof_review && kind < LEAN_LEMMA) {
        die("%s: @proofReview requires a lemma, theorem, or corollary block", rel);
    }
}

static void lean_doc_body(Buf *b, LeanDoc *doc, int for_tex) {
    Buf *natural = doc->nl.n ? &doc->nl : &doc->plain;
    if (natural->n) {
        addn(b, natural->s, natural->n);
    }
    if (doc->formula.n) {
        size_t formula_len = lean_doc_trimmed_len(&doc->formula);
        if (b->n && b->s[b->n - 1] != '\n') {
            ch(b, '\n');
        }
        if (for_tex) {
            ch(b, '\n');
        }
        if (formula_len < 2 || strncmp(doc->formula.s, "$$", 2)) {
            add(b, "$$");
        }
        addn(b, doc->formula.s, formula_len);
        if (formula_len < 2 || strncmp(doc->formula.s + formula_len - 2, "$$", 2)) {
            add(b, "$$");
        }
        add(b, for_tex ? "\n\n" : "\n");
    }
    if (doc->proof.n) {
        if (for_tex) {
            add(b, "\\begin{proof}\n");
        } else {
            /* A display formula already puts the proof on a new line. */
            if (!doc->formula.n) {
                add(b, "\\\\\n");
            }
            add(b, "\\textit{Proof.} ");
        }
        addn(b, doc->proof.s, doc->proof.n);
        if (for_tex) {
            add(b, "\n\\end{proof}\n");
        } else if (!doc->ref.n) {
            add(b, "\n");
        }
    }
    if (!for_tex && doc->ref.n) {
        if (doc->proof.n || (natural->n && !doc->formula.n)) {
            add(b, "\\\\\n");
        }
        add(b, "\\textit{Source.} ");
        addn(b, doc->ref.s, doc->ref.n);
    }
}


int lean_doc_hover(Buf *name, Buf *body, const char *text) {
    LeanDoc doc = lean_doc_parse(text, strlen(text), NULL, 0);
    if (doc.name.n) addn(name, doc.name.s, lean_doc_trimmed_len(&doc.name));
    if (doc.annotated) lean_doc_body(body, &doc, 0);
    int formatted = doc.annotated;
    lean_doc_free(&doc);
    return formatted;
}

/* Parse a standalone appendix marker and return its line's end. */
static int appendix_directive(const char *s, size_t n, size_t i, size_t *next, char **name) {
    if (i && s[i - 1] != '\n') {
        return 0;
    }
    size_t line_end = i;
    while (line_end < n && s[line_end] != '\n') {
        line_end++;
    }
    size_t p = i;
    while (p < line_end && (s[p] == ' ' || s[p] == '\t' || s[p] == '\r')) {
        p++;
    }
    static const char start[] = "--myne:appendix_start";
    static const char end[] = "--myne:appendix_end";
    if (line_end - p >= sizeof(start) - 1 &&
        !memcmp(s + p, start, sizeof(start) - 1) &&
        (p + sizeof(start) - 1 == line_end || isspace((unsigned char)s[p + sizeof(start) - 1]))) {
        p += sizeof(start) - 1;
        while (p < line_end && isspace((unsigned char)s[p])) {
            p++;
        }
        size_t tail = line_end;
        while (tail > p && isspace((unsigned char)s[tail - 1])) {
            tail--;
        }
        if (tail == p) {
            die("--myne:appendix_start requires a name");
            *next = line_end < n ? line_end + 1 : line_end;
            return 1;
        }
        *name = slice(s + p, tail - p);
        *next = line_end < n ? line_end + 1 : line_end;
        return 1;
    }
    if (line_end - p >= sizeof(end) - 1 &&
        !memcmp(s + p, end, sizeof(end) - 1)) {
        p += sizeof(end) - 1;
        while (p < line_end && isspace((unsigned char)s[p])) {
            p++;
        }
        if (p == line_end) {
            *next = line_end < n ? line_end + 1 : line_end;
            return 2;
        }
    }
    return 0;
}

/* Segments keep document order while distinguishing prose from Lean code. */
static void segment(int kind, const char *s, size_t n) {
    if (!n && kind != SEG_BOX_CLOSE) {
        return;
    }
    Segment *target = appendix_capture ? appendix_segs : segs;
    int *count = appendix_capture ? &nappendix_segs : &nsegs;
    if (*count >= MAX_SEGS) {
        die("document has too many segments");
        return;
    }
    target[*count].kind = kind;
    target[*count].doc_name = NULL;
    target[*count].doc_nl = NULL;
    target[*count].doc_formula = NULL;
    target[*count].label = NULL;
    target[*count].file = -1;
    target[*count].source_offset = 0;
    target[*count].capture = 0;
    target[*count].capture_body = NULL;
    target[*count].declaration_kind = LEAN_CODE;
    target[*count].statement_review = REVIEW_NOT_RECORDED;
    target[*count].proof_review = REVIEW_NOT_RECORDED;
    target[(*count)++].s = slice(s, n);
}

static void markdown_tex(Buf *b, const char *s, size_t n, int isroot, int *top_heading_seen,
                         int *math_mode);
void flatten(int id, int depth);

/* Follow headings across includes in reading order. A literal \appendix
   lasts to the end of the document. A heading such as "Appendix A. Proofs"
   covers only that heading and its descendants. */
static int appendix_level;

static void track_appendix(const char *s, size_t n, size_t i) {
    if (appendix_level == 1 || tex_is_escaped(s, i)) return;
    size_t k = i + 1;
    while (k < n && isalpha((unsigned char)s[k])) k++;
    if (k - i == 9 && !memcmp(s + i, "\\appendix", 9)) {
        appendix_level = 1;
        return;
    }
    char cmd[16];
    if (k - i > sizeof(cmd)) return;
    memcpy(cmd, s + i + 1, k - i - 1);
    cmd[k - i - 1] = 0;
    int level = structural(cmd);
    if (level < 2 || (appendix_level && level > appendix_level)) return;
    char *title;
    if (!arg_at(s, n, &k, &title)) return;
    const char *name = trim(title);
    size_t word = 0;
    while (isalpha((unsigned char)name[word])) word++;
    int appendix = (word == 8 && !strncasecmp(name, "appendix", word)) ||
                   (word == 10 && !strncasecmp(name, "appendices", word));
    appendix_level = appendix ? level : 0;
    free(title);
}

/* Expand includes at their source location to retain document order. */
static void expand_text(const char *source, const char *s, size_t n, int depth) {
    size_t start = 0;
    for (size_t i = 0; i < n;) {
        if (s[i] == '%' && !tex_is_escaped(s, i)) {
            while (i < n && s[i] != '\n') {
                i++;
            }
            continue;
        }
        size_t end;
        char *ref = NULL;
        if (s[i] == '\\' && graphic_at(s, n, i, &end, &ref)) {
            segment(0, s + start, i - start);
            char *path = path_from(source, ref), *relative = project_rel(path);
            if (!relative) {
                die("missing graphic %s from %s", ref, source);
            } else {
                Buf graphic = {0};
                add(&graphic, "\\includegraphics{");
                add(&graphic, relative);
                ch(&graphic, '}');
                segment(0, graphic.s, graphic.n);
                free(graphic.s);
            }
            free(path);
            free(relative);
            free(ref);
            i = end;
            start = i;
        } else if (s[i] == '\\' && include_at(s, n, i, &end, &ref)) {
            segment(0, s + start, i - start);
            char *child = resolve(source, ref);
            free(ref);
            if (!child) {
                die("missing include in %s", source);
                return;
            }
            int j = file_index(child);
            free(child);
            if (j < 0) {
                die("untracked include in %s", source);
                return;
            }
            flatten(j, depth + 1);
            i = end;
            start = i;
        } else {
            if (s[i] == '\\' && lean_hover_enabled && !appendix_hover_enabled && !appendix_capture)
                track_appendix(s, n, i);
            i++;
        }
    }
    segment(SEG_TEXT, s + start, n - start);
}

/* Check only the capture directive here. Other tags matter once the group is known. */
static int capture_header(const File *f, size_t header, size_t close, int *annotated) {
    const char *s = f->data;
    int explicit_block = 0;
    *annotated = 0;
    for (size_t line = header + 3; line < close;) {
        size_t end = line;
        while (end < close && s[end] != '\n') end++;
        const char *tag;
        size_t len, value;
        if (lean_doc_tag(s + line, end - line, &tag, &len, &value)) {
            *annotated = 1;
            if (len == 7 && !memcmp(tag, "capture", 7)) {
                size_t tail = end;
                while (tail > line + value && isspace((unsigned char)s[tail - 1])) tail--;
                if (explicit_block || tail - line - value != 5 ||
                    memcmp(s + line + value, "block", 5)) {
                    die("%s: expected a single @capture block directive", f->rel);
                    return 0;
                }
                explicit_block = 1;
            }
        }
        line = end + 1;
    }
    return explicit_block;
}

/* Only a standalone line comment closes a group. */
static size_t capture_marker(const char *s, size_t n, size_t i) {
    if (i && s[i - 1] != '\n') return 0;
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r')) i++;
    const char marker[] = "--myne:end";
    if (n - i < sizeof(marker) - 1 || memcmp(s + i, marker, sizeof(marker) - 1)) return 0;
    i += sizeof(marker) - 1;
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r')) i++;
    if (i < n && s[i] != '\n') return 0;
    return i < n ? i + 1 : n;
}

/* Match once before include discovery so member docs are code in every pass.
   Either doc opener can explicitly start a group. Only module docs can do so implicitly. */
void lean_find_captures(File *f) {
    const char *s = f->data;
    size_t n = strlen(s), header = n, begin = n, capacity = 0;
    size_t legacy_count = 0, first_legacy = 0;
    int explicit_block = 0, annotated = 0;
    for (size_t i = 0; i < n;) {
        if (!explicit_block && lean_doc_at(s, n, i)) {
            size_t close = lean_doc_close(s, n, i);
            if (close == n) {
                die("unclosed Lean comment in %s", f->rel);
                return;
            }
            int tags;
            explicit_block = capture_header(f, i, close, &tags);
            if (failed) return;
            if (explicit_block || s[i + 2] == '!') {
                header = i;
                begin = close + 2;
                annotated = tags;
            }
            i = close + 2;
            continue;
        }
        size_t next = capture_marker(s, n, i);
        if (!next) {
            i = lean_skip_non_doc(s, n, i);
            continue;
        }
        if (header == n) {
            die("%s: --myne:end without a preceding /-! comment or @capture block", f->rel);
            return;
        }
        size_t end = i;
        while (end > begin && isspace((unsigned char)s[end - 1])) end--;
        if (end == begin) {
            die("empty @capture block in %s", f->rel);
            return;
        }
        if (s[header + 2] == '-') {
            if (!legacy_count) first_legacy = header;
            legacy_count++;
        } else if (!annotated) {
            size_t line = 1;
            for (size_t j = 0; j < header; j++) line += s[j] == '\n';
            fprintf(stderr, "myne: warning: %s:%zu: implicit /-! capture has no @ tags. "
                    "Check the placement of --myne:end.\n", f->rel, line);
        }
        if (f->ncaptures == capacity) {
            capacity = capacity ? capacity * 2 : 8;
            f->captures = realloc(f->captures, capacity * sizeof(*f->captures));
            if (!f->captures) exit(2);
        }
        f->captures[f->ncaptures++] = (LeanCapture){header, end, next};
        header = n;
        explicit_block = 0;
        i = next;
    }
    if (legacy_count) {
        size_t line = 1;
        for (size_t j = 0; j < first_legacy; j++) line += s[j] == '\n';
        fprintf(stderr, "myne: warning: %s:%zu: accepted %zu legacy /-- capture%s. "
                "Use /-! ... -/ for @capture block.\n", f->rel, line, legacy_count,
                legacy_count == 1 ? "" : "s");
    }
    if (explicit_block) die("missing --myne:end for @capture block in %s", f->rel);
}

const LeanCapture *lean_capture_at(const File *f, size_t header) {
    size_t lo = 0, hi = f->ncaptures;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (f->captures[mid].header < header) lo = mid + 1;
        else hi = mid;
    }
    return lo < f->ncaptures && f->captures[lo].header == header ? &f->captures[lo] : NULL;
}

/* A single declaration ends at a blank line, another doc, or an appendix boundary. */
static size_t lean_code_end(const char *s, size_t n, size_t begin) {
    for (size_t i = begin; i < n; i = lean_skip_non_doc(s, n, i)) {
        /* Indented field docs belong to the enclosing structure. */
        if (lean_doc_at(s, n, i) && (i == begin || s[i - 1] == '\n' || s[i + 2] == '!')) return i;
        if (!i || s[i - 1] == '\n') {
            if (s[i] == '\n' || (s[i] == '\r' && i + 1 < n && s[i + 1] == '\n')) return i;
            size_t next = 0;
            char *name = NULL;
            int directive = appendix_directive(s, n, i, &next, &name);
            free(name);
            if (directive) return i;
        }
    }
    return n;
}

/* Render module prose, single declarations, and captured groups in source order. */
void flatten(int id, int depth) {
    if (!depth) appendix_level = 0;
    if (depth > MAX_FILES) {
        die("inclusion depth exceeded");
        return;
    }
    File *f = &files[id];
    const char *s = f->data;
    size_t n = strlen(s);
    if (!f->lean) {
        expand_text(f->rel, s, n, depth);
        return;
    }
    int top_heading_seen = 0;
    size_t line = 1, line_cursor = 0;
    for (size_t i = 0; i < n;) {
        size_t next = 0;
        char *appendix_name = NULL;
        int directive = appendix_directive(s, n, i, &next, &appendix_name);
        if (directive) {
            if (failed) {
                free(appendix_name);
                return;
            }
            if (directive == 1) {
                if (appendix_capture) {
                    die("nested --myne:appendix_start in %s", f->rel);
                    free(appendix_name);
                    return;
                }
                if (nappendix_segs >= MAX_SEGS) {
                    die("document has too many appendix segments");
                    free(appendix_name);
                    return;
                }
                appendix_segs[nappendix_segs++] =
                    (Segment){.kind = SEG_APPENDIX_START, .s = appendix_name, .file = -1};
                appendix_capture = 1;
            } else {
                if (!appendix_capture) {
                    die("--myne:appendix_end without appendix_start in %s", f->rel);
                    return;
                }
                appendix_capture = 0;
            }
            i = next;
            continue;
        }
        if (!lean_doc_at(s, n, i)) {
            i = lean_skip_non_doc(s, n, i);
            continue;
        }
        const LeanCapture *capture = lean_capture_at(f, i);
        int box_doc = capture || s[i + 2] == '-';
        size_t start = i + 3, j = lean_doc_close(s, n, i);
        if (j == n) {
            die("unclosed Lean comment in %s", f->rel);
            return;
        }
        size_t begin = j + 2;
        size_t code_end = begin;
        size_t resume = begin;
        if (box_doc) {
            while (begin < n && isspace((unsigned char)s[begin])) {
                begin++;
            }
            LeanDoc doc = lean_doc_parse(s + start, j - start, f, 0);
            char *hover_name = doc.name.n ? slice(doc.name.s, lean_doc_trimmed_len(&doc.name)) : NULL;
            char *hover_nl = doc.nl.n ? slice(doc.nl.s, lean_doc_trimmed_len(&doc.nl)) : NULL;
            char *hover_formula = doc.formula.n ? slice(doc.formula.s, lean_doc_trimmed_len(&doc.formula)) : NULL;
            resume = capture ? capture->next : lean_code_end(s, n, begin);
            code_end = capture ? capture->end : resume;
            while (code_end > begin && isspace((unsigned char)s[code_end - 1])) code_end--;
            int declaration = code_end > begin ?
                lean_doc_kind(&doc, s + begin, code_end - begin) : LEAN_CODE;
            lean_doc_validate_review(&doc, declaration, f->rel);
            if (code_end > begin) {
                const char *kind_name = lean_kind_name(declaration);
                Buf label = {0};
                add(&label, kind_name);
                ch(&label, '|');
                if (doc.name.n) {
                    addn(&label, doc.name.s, lean_doc_trimmed_len(&doc.name));
                } else {
                    add(&label, kind_name);
                }
                segment(SEG_BOX_OPEN, label.s, label.n);
                Segment *box = appendix_capture ? &appendix_segs[nappendix_segs - 1]
                                                 : &segs[nsegs - 1];
                box->capture = capture != NULL;
                box->hover = lean_hover_enabled &&
                             (appendix_hover_enabled || (!appendix_capture && !appendix_level));
                if (lean_hover_enabled) {
                    box->file = id;
                    while (line_cursor < begin) line += s[line_cursor++] == '\n';
                    box->first_line = line;
                    while (line_cursor < code_end) line += s[line_cursor++] == '\n';
                    box->last_line = line;
                    if (box->hover) {
                        /* Lean normalizes CRLF, so send source lines, not raw byte offsets. */
                        char range[48];
                        snprintf(range, sizeof(range), "%zu-%zu ", box->first_line, line);
                        add(&f->hover_ranges, range);
                    } else f->skipped_appendix_hovers = 1;
                }
                box->statement_review = doc.statement_review;
                box->proof_review = doc.proof_review;
                if (doc.label.n) {
                    box->label = slice(doc.label.s, lean_doc_trimmed_len(&doc.label));
                }
                free(label.s);
                Buf body = {0};
                if (doc.annotated) {
                    lean_doc_body(&body, &doc, 0);
                } else {
                    addn(&body, s + start, j - start);
                }
                expand_text(f->rel, body.s ? body.s : "", body.n, depth);
                if (capture && lean_hover_enabled) box->capture_body = body.s;
                else free(body.s);
                segment(SEG_CODE, s + begin, code_end - begin);
                Segment *code = appendix_capture ? &appendix_segs[nappendix_segs - 1]
                                                 : &segs[nsegs - 1];
                code->file = id;
                code->hover = box->hover;
                code->capture = capture != NULL;
                code->source_offset = begin;
                code->declaration_kind = declaration;
                code->doc_name = hover_name;
                code->doc_nl = hover_nl;
                code->doc_formula = hover_formula;
                hover_name = hover_nl = hover_formula = NULL;
            }
            lean_doc_free(&doc);
            free(hover_name);
            free(hover_nl);
            free(hover_formula);
        }
        if (box_doc && code_end > begin) {
            segment(SEG_BOX_CLOSE, "", 0);
            i = resume;
            continue;
        } else {
            Buf body = {0};
            markdown_tex(&body, s + start, j - start, id == root_index, &top_heading_seen, NULL);
            expand_text(f->rel, body.s ? body.s : "", body.n, depth);
            free(body.s);
        }
        i = j + 2;
    }
}

/* Convert Markdown headings into the common TeX and HTML heading model. */
typedef struct {
    const char *unicode, *latex;
} TexMathSymbol;

/* Unicode symbols commonly used in Lean formulas, with commands available in amsmath/amssymb. */
static const TexMathSymbol tex_math_symbols[] = {
    {"α", "\\alpha"}, {"β", "\\beta"}, {"γ", "\\gamma"}, {"δ", "\\delta"},
    {"ε", "\\epsilon"}, {"ζ", "\\zeta"}, {"η", "\\eta"}, {"θ", "\\theta"},
    {"ι", "\\iota"}, {"κ", "\\kappa"}, {"λ", "\\lambda"}, {"μ", "\\mu"},
    {"ν", "\\nu"}, {"ξ", "\\xi"}, {"ο", "o"}, {"π", "\\pi"},
    {"ρ", "\\rho"}, {"σ", "\\sigma"}, {"τ", "\\tau"}, {"υ", "\\upsilon"},
    {"φ", "\\phi"}, {"χ", "\\chi"}, {"ψ", "\\psi"}, {"ω", "\\omega"},
    {"Α", "A"}, {"Β", "B"}, {"Γ", "\\Gamma"}, {"Δ", "\\Delta"},
    {"Ε", "E"}, {"Ζ", "Z"}, {"Η", "H"}, {"Θ", "\\Theta"},
    {"Ι", "I"}, {"Κ", "K"}, {"Λ", "\\Lambda"}, {"Μ", "M"},
    {"Ν", "N"}, {"Ξ", "\\Xi"}, {"Ο", "O"}, {"Π", "\\Pi"},
    {"Ρ", "P"}, {"Σ", "\\Sigma"}, {"Τ", "T"}, {"Υ", "\\Upsilon"},
    {"Φ", "\\Phi"}, {"Χ", "X"}, {"Ψ", "\\Psi"}, {"Ω", "\\Omega"},
    {"ϵ", "\\varepsilon"}, {"ϑ", "\\vartheta"}, {"ϰ", "\\varkappa"},
    {"ϕ", "\\varphi"}, {"ϱ", "\\varrho"}, {"ϖ", "\\varpi"}, {"ϴ", "\\Theta"},
    {"ς", "\\varsigma"}, {"ℓ", "\\ell"}, {"ı", "\\imath"}, {"ȷ", "\\jmath"},
    {"∞", "\\infty"}, {"∂", "\\partial"}, {"∇", "\\nabla"},
    {"√", "\\sqrt"}, {"∛", "\\sqrt[3]"}, {"∜", "\\sqrt[4]"},
    {"∑", "\\sum"}, {"∏", "\\prod"}, {"∐", "\\coprod"},
    {"∫", "\\int"}, {"∬", "\\iint"}, {"∭", "\\iiint"}, {"∮", "\\oint"},
    {"∯", "\\oint\\!\\!\\int"}, {"∰", "\\oint\\!\\!\\iiint"},
    {"∀", "\\forall"}, {"∃", "\\exists"}, {"∄", "\\nexists"},
    {"¬", "\\neg"}, {"∧", "\\land"}, {"∨", "\\lor"}, {"⊻", "\\veebar"},
    {"⊤", "\\top"}, {"⊥", "\\bot"}, {"∴", "\\therefore"}, {"∵", "\\because"},
    {"∈", "\\in"}, {"∉", "\\notin"}, {"∋", "\\ni"}, {"∌", "\\not\\ni"},
    {"⊂", "\\subset"}, {"⊃", "\\supset"}, {"⊆", "\\subseteq"},
    {"⊇", "\\supseteq"}, {"⊄", "\\nsubset"}, {"⊈", "\\nsubseteq"},
    {"⊏", "\\sqsubset"}, {"⊐", "\\sqsupset"}, {"⊑", "\\sqsubseteq"},
    {"⊒", "\\sqsupseteq"},
    {"∪", "\\cup"}, {"∩", "\\cap"}, {"∖", "\\setminus"}, {"∅", "\\emptyset"},
    {"℘", "\\wp"}, {"ℵ", "\\aleph"}, {"ℶ", "\\beth"},
    {"ℏ", "\\hbar"}, {"ℑ", "\\Im"}, {"ℜ", "\\Re"},
    {"ℒ", "\\mathcal{L}"},
    {"ℕ", "\\mathbb{N}"}, {"ℤ", "\\mathbb{Z}"}, {"ℚ", "\\mathbb{Q}"},
    {"ℝ", "\\mathbb{R}"}, {"ℂ", "\\mathbb{C}"}, {"ℙ", "\\mathbb{P}"},
    {"≤", "\\leq"}, {"≥", "\\geq"}, {"≠", "\\neq"}, {"≈", "\\approx"},
    {"≃", "\\simeq"}, {"≅", "\\cong"}, {"≡", "\\equiv"}, {"≢", "\\not\\equiv"},
    {"≐", "\\doteq"}, {"≍", "\\asymp"}, {"≌", "\\doteqdot"},
    {"∼", "\\sim"}, {"≁", "\\not\\sim"}, {"≊", "\\approxeq"},
    {"≜", "\\triangleq"}, {"≲", "\\lesssim"}, {"≳", "\\gtrsim"},
    {"≶", "\\lessgtr"}, {"≷", "\\gtrless"}, {"≦", "\\leqslant"},
    {"≧", "\\geqslant"},
    {"≔", "\\mathrel{:=}"}, {"≕", "\\mathrel{=:}"}, {"∝", "\\propto"},
    {"≪", "\\ll"}, {"≫", "\\gg"}, {"≺", "\\prec"}, {"≻", "\\succ"},
    {"≼", "\\preceq"}, {"≽", "\\succeq"}, {"⊢", "\\vdash"},
    {"▸", "\\triangleright"},
    {"⊣", "\\dashv"}, {"⊨", "\\models"}, {"⊩", "\\Vdash"},
    {"←", "\\leftarrow"}, {"→", "\\rightarrow"}, {"↔", "\\leftrightarrow"},
    {"↑", "\\uparrow"}, {"↓", "\\downarrow"},
    {"⇐", "\\Leftarrow"}, {"⇒", "\\Rightarrow"}, {"⇔", "\\Leftrightarrow"},
    {"↦", "\\mapsto"}, {"↪", "\\hookrightarrow"}, {"↩", "\\hookleftarrow"},
    {"↼", "\\leftharpoonup"}, {"↽", "\\leftharpoondown"},
    {"↾", "\\upharpoonright"}, {"↿", "\\upharpoonleft"},
    {"⇀", "\\rightharpoonup"}, {"⇁", "\\rightharpoondown"},
    {"⇂", "\\downharpoonright"}, {"⇃", "\\downharpoonleft"},
    {"⇋", "\\leftrightharpoons"}, {"⇌", "\\rightleftharpoons"},
    {"↗", "\\nearrow"}, {"↘", "\\searrow"}, {"↙", "\\swarrow"},
    {"↖", "\\nwarrow"}, {"↕", "\\updownarrow"}, {"⇑", "\\Uparrow"},
    {"⇓", "\\Downarrow"}, {"⇕", "\\Updownarrow"}, {"⟶", "\\longrightarrow"},
    {"⟵", "\\longleftarrow"}, {"⟷", "\\longleftrightarrow"},
    {"⟹", "\\Longrightarrow"}, {"⟸", "\\Longleftarrow"},
    {"⟺", "\\Longleftrightarrow"}, {"⟼", "\\longmapsto"},
    {"↣", "\\rightarrowtail"}, {"↠", "\\twoheadrightarrow"},
    {"↬", "\\leadsto"}, {"⤳", "\\rightsquigarrow"},
    {"±", "\\pm"}, {"∓", "\\mp"}, {"×", "\\times"}, {"÷", "\\div"},
    {"·", "\\cdot"}, {"⋅", "\\cdot"}, {"∘", "\\circ"}, {"∙", "\\bullet"},
    {"∗", "\\ast"}, {"⋆", "\\star"}, {"⊕", "\\oplus"}, {"⊖", "\\ominus"},
    {"⊗", "\\otimes"}, {"⊘", "\\oslash"}, {"⊙", "\\odot"},
    {"⊞", "\\boxplus"}, {"⊟", "\\boxminus"}, {"⊠", "\\boxtimes"},
    {"⊡", "\\boxdot"}, {"∔", "\\dotplus"}, {"∸", "\\dotminus"},
    {"∣", "\\mid"}, {"∤", "\\nmid"}, {"∥", "\\parallel"},
    {"∦", "\\nparallel"}, {"∠", "\\angle"}, {"∡", "\\measuredangle"},
    {"∢", "\\sphericalangle"}, {"∟", "\\angle"}, {"⋈", "\\bowtie"},
    {"⋉", "\\ltimes"},
    {"⋊", "\\rtimes"}, {"⊓", "\\sqcap"}, {"⊔", "\\sqcup"}, {"⌊", "\\lfloor"},
    {"⌋", "\\rfloor"}, {"⌈", "\\lceil"}, {"⌉", "\\rceil"},
    {"⟨", "\\langle"}, {"⟩", "\\rangle"},
    {"⟪", "\\langle\\!\\langle"}, {"⟫", "\\rangle\\!\\rangle"},
    {"…", "\\ldots"}, {"⋯", "\\cdots"},
    {"⋮", "\\vdots"}, {"⋱", "\\ddots"}, {"′", "\\prime"}, {"″", "\\prime\\prime"},
    {"−", "-"}, {"⁄", "/"}, {" ", "~"},
    {"⁰", "^{0}"}, {"¹", "^{1}"}, {"²", "^{2}"}, {"³", "^{3}"},
    {"⁴", "^{4}"}, {"⁵", "^{5}"}, {"⁶", "^{6}"}, {"⁷", "^{7}"},
    {"⁸", "^{8}"}, {"⁹", "^{9}"}, {"⁺", "^{+}"}, {"⁻", "^{-}"},
    {"⁼", "^{=}"}, {"⁽", "^{(}"}, {"⁾", "^{)}"}, {"ⁿ", "^{n}"},
    {"ⁱ", "^{i}"}, {"ᵈ", "^{d}"}, {"₀", "_{0}"}, {"₁", "_{1}"}, {"₂", "_{2}"},
    {"₃", "_{3}"}, {"₄", "_{4}"}, {"₅", "_{5}"}, {"₆", "_{6}"},
    {"₇", "_{7}"}, {"₈", "_{8}"}, {"₉", "_{9}"}, {"₊", "_{+}"},
    {"₋", "_{-}"}, {"₌", "_{=}"}, {"₍", "_{(}"}, {"₎", "_{)}"},
    {"ₐ", "_{a}"}, {"ₑ", "_{e}"}, {"ₒ", "_{o}"}, {"ₓ", "_{x}"},
    {"ₕ", "_{h}"}, {"ₖ", "_{k}"}, {"ₗ", "_{l}"}, {"ₘ", "_{m}"},
    {"ₙ", "_{n}"}, {"ₚ", "_{p}"}, {"ₛ", "_{s}"}, {"ₜ", "_{t}"}
};

static void tex_inline_code(Buf *b, const char *s, size_t n) {
    add(b, "\\texttt{");
    for (size_t i = 0; i < n; i++) {
        switch (s[i]) {
        case '\\': add(b, "\\textbackslash{}"); break;
        case '{': add(b, "\\{"); break;
        case '}': add(b, "\\}"); break;
        case '$': add(b, "\\$"); break;
        case '&': add(b, "\\&"); break;
        case '%': add(b, "\\%"); break;
        case '#': add(b, "\\#"); break;
        case '_': add(b, "\\_"); break;
        case '^': add(b, "\\textasciicircum{}"); break;
        case '~': add(b, "\\textasciitilde{}"); break;
        default: ch(b, s[i]); break;
        }
    }
    ch(b, '}');
}

static void tex_math_text(Buf *b, const char *s, size_t n, int *math_mode) {
    for (size_t i = 0; i < n;) {
        if (!*math_mode && s[i] == '`') {
            size_t ticks, close = inline_code_close(s, n, i, &ticks);
            if (close < n) {
                tex_inline_code(b, s + i + ticks, close - i - ticks);
                i = close + ticks;
                continue;
            }
        }
        if (s[i] == '\\' && !tex_is_escaped(s, i)) {
            size_t end;
            char *key = NULL;
            if (tex_reference_at(s, n, i, &end, &key)) {
                addn(b, s + i, end - i);
                free(key);
                i = end;
                continue;
            }
        }
        if (s[i] == '$' && !tex_is_escaped(s, i)) {
            int delimiter = i + 1 < n && s[i + 1] == '$' ? 2 : 1;
            if (!*math_mode) {
                *math_mode = delimiter;
            } else if (*math_mode == delimiter) {
                *math_mode = 0;
            }
            addn(b, s + i, (size_t)delimiter);
            i += (size_t)delimiter;
            continue;
        }
        if (s[i] == '\\' && !tex_is_escaped(s, i) && i + 1 < n &&
            (s[i + 1] == '(' || s[i + 1] == '[')) {
            int delimiter = s[i + 1] == '(' ? 3 : 4;
            if (!*math_mode) {
                *math_mode = delimiter;
            }
            addn(b, s + i, 2);
            i += 2;
            continue;
        }
        if (s[i] == '\\' && !tex_is_escaped(s, i) && i + 1 < n &&
            (s[i + 1] == ')' || s[i + 1] == ']')) {
            int delimiter = s[i + 1] == ')' ? 3 : 4;
            if (*math_mode == delimiter) {
                *math_mode = 0;
            }
            addn(b, s + i, 2);
            i += 2;
            continue;
        }
        {
            int replaced = 0;
            for (size_t j = 0; j < sizeof(tex_math_symbols) / sizeof(*tex_math_symbols); j++) {
                size_t len = strlen(tex_math_symbols[j].unicode);
                if (i + len <= n && !memcmp(s + i, tex_math_symbols[j].unicode, len)) {
                    const char *latex = tex_math_symbols[j].latex;
                    if (!*math_mode && latex[0] == '_') {
                        add(b, "\\textsubscript{");
                        addn(b, latex + 2, strlen(latex) - 3);
                        ch(b, '}');
                    } else if (!*math_mode && latex[0] == '^') {
                        add(b, "\\textsuperscript{");
                        addn(b, latex + 2, strlen(latex) - 3);
                        ch(b, '}');
                    } else {
                        if (!*math_mode) add(b, "\\ensuremath{");
                        add(b, latex);
                        if (!*math_mode) ch(b, '}');
                    }
                    size_t latex_len = strlen(latex);
                    if (i + len < n && isalpha((unsigned char)s[i + len]) &&
                        latex_len && isalpha((unsigned char)latex[latex_len - 1])) {
                        ch(b, ' ');
                    }
                    i += len;
                    replaced = 1;
                    break;
                }
            }
            if (replaced) {
                continue;
            }
        }
        ch(b, s[i++]);
    }
}

static void markdown_tex(Buf *b, const char *s, size_t n, int isroot, int *top_heading_seen,
                         int *math_mode) {
    for (size_t i = 0; i < n;) {
        size_t e = i;
        while (e < n && s[e] != '\n') {
            e++;
        }
        size_t h = i;
        while (h < e && (s[h] == ' ' || s[h] == '\t')) {
            h++;
        }
        size_t k = h;
        while (k < e && s[k] == '#') {
            k++;
        }
        if ((!math_mode || !*math_mode) && k > h && k < e && s[k] == ' ') {
            const char *cmd = k - h == 1 ? (!*top_heading_seen && isroot ? "title"
                                             : !*top_heading_seen        ? "chapter"
                                                                        : "section")
                                         : (k - h == 2   ? "section"
                                            : k - h == 3 ? "subsection"
                                                         : "subsubsection");
            if (k - h == 1) {
                *top_heading_seen = 1;
            }
            size_t tail = e;
            while (tail > k + 1 && isspace((unsigned char)s[tail - 1])) {
                tail--;
            }
            ch(b, '\\');
            add(b, cmd);
            ch(b, '{');
            if (math_mode) {
                tex_math_text(b, s + k + 1, tail - k - 1, math_mode);
            } else {
                addn(b, s + k + 1, tail - k - 1);
            }
            add(b, "}\n");
            if (k - h == 1 && isroot) {
                add(b, "\\maketitle\n");
            }
        } else {
            if (math_mode) {
                tex_math_text(b, s + i, e - i, math_mode);
            } else {
                addn(b, s + i, e - i);
            }
            ch(b, '\n');
        }
        i = e < n ? e + 1 : e;
    }
}

static void lean_doc_tex_heading(Buf *out, const LeanDoc *doc, const char *environment) {
    if (!environment && !doc->ref.n) return;
    int title = environment && (doc->name.n || doc->ref.n);
    if (environment) {
        add(out, "\n\\begin{");
        add(out, environment);
        ch(out, '}');
    }
    if (title) {
        /* Group the whole heading so neither the literal brackets nor citation
           options like [p. 12] can close the theorem's optional argument. */
        add(out, doc->ref.n ? "[{" : "[");
        if (doc->name.n) addn(out, doc->name.s, lean_doc_trimmed_len(&doc->name));
        if (doc->name.n && doc->ref.n) ch(out, ' ');
    }
    if (doc->ref.n) {
        int math_mode = 0;
        size_t len = lean_doc_trimmed_len(&doc->ref);
        /* Keep the final newline if a comment would swallow the closing brackets. */
        for (size_t i = len; i && doc->ref.s[i - 1] != '\n'; i--) {
            if (doc->ref.s[i - 1] == '%' && !tex_is_escaped(doc->ref.s, i - 1)) {
                len = doc->ref.n;
                break;
            }
        }
        ch(out, '[');
        tex_math_text(out, doc->ref.s, len, &math_mode);
        ch(out, ']');
    }
    if (title) add(out, doc->ref.n ? "}]" : "]");
    ch(out, '\n');
}

static void lean_doc_labels(Buf *out, const char *source, size_t n, const Buf *custom) {
    size_t custom_len = lean_doc_trimmed_len(custom);
    size_t cursor = 0;
    char *name;
    while ((name = lean_next_name(source, n, &cursor))) {
        if (!(custom_len == strlen(name) &&
              !memcmp(custom->s, name, custom_len))) {
            add(out, "\\label{");
            add(out, name);
            add(out, "}\n");
        }
        free(name);
    }
    if (custom_len) {
        add(out, "\\label{");
        addn(out, custom->s, custom_len);
        add(out, "}\n");
    }
}

/* Each Lean file has an independent TeX translation for the worker pool. */
static void translate_lean(File *f, int isroot) {
    const char *s = f->data;
    size_t n = strlen(s);
    Buf b = {0}, appendix_tex = {0};
    int top_heading_seen = 0, appendix_open = 0, math_mode = 0;
    for (size_t i = 0; i < n;) {
        size_t next = 0;
        char *appendix_name = NULL;
        int directive = appendix_directive(s, n, i, &next, &appendix_name);
        if (directive) {
            if (failed) {
                free(appendix_name);
                break;
            }
            if (directive == 1) {
                if (appendix_open) {
                    die("nested --myne:appendix_start in %s", f->rel);
                    free(appendix_name);
                    break;
                }
                add(&appendix_tex, "\\section{");
                add(&appendix_tex, appendix_name);
                add(&appendix_tex, "}\n");
                appendix_open = 1;
            } else {
                if (!appendix_open) {
                    die("--myne:appendix_end without appendix_start in %s", f->rel);
                    break;
                }
                appendix_open = 0;
            }
            free(appendix_name);
            i = next;
            continue;
        }
        Buf *out = appendix_open ? &appendix_tex : &b;
        if (!lean_doc_at(s, n, i)) {
            i = lean_skip_non_doc(s, n, i);
            continue;
        }
        const LeanCapture *capture = lean_capture_at(f, i);
        int box_doc = capture || s[i + 2] == '-';
        size_t start = i + 3, j = lean_doc_close(s, n, i);
        if (j == n) {
            break;
        }
        i = j + 2;
        if (box_doc) {
            while (i < n && isspace((unsigned char)s[i])) {
                i++;
            }
            size_t begin = i;
            /* Translation visits each file once, including for HTML-only builds. */
            LeanDoc doc = lean_doc_parse(s + start, j - start, f, 1);
            i = capture ? capture->next : lean_code_end(s, n, begin);
            size_t code_end = capture ? capture->end : i;
            int declaration = code_end > begin ?
                lean_doc_kind(&doc, s + begin, code_end - begin) : LEAN_CODE;
            lean_doc_validate_review(&doc, declaration, f->rel);
            if (code_end > begin) {
                const char *environment = lean_environment(declaration);
                lean_doc_tex_heading(out, &doc, environment);
                if (environment) {
                    f->has_boxes = 1;
                    lean_doc_labels(out, s + begin, code_end - begin, &doc.label);
                }
                if (doc.annotated) {
                    Buf body = {0};
                    lean_doc_body(&body, &doc, 1);
                    markdown_tex(out, body.s ? body.s : "", body.n, isroot, &top_heading_seen,
                                 &math_mode);
                    free(body.s);
                } else {
                    markdown_tex(out, s + start, j - start, isroot, &top_heading_seen, &math_mode);
                }
                if (environment) {
                    add(out, "\n\\end{");
                    add(out, environment);
                    add(out, "}\n");
                }
                lean_doc_free(&doc);
                continue;
            }
            lean_doc_free(&doc);
        }
        markdown_tex(out, s + start, j - start, isroot, &top_heading_seen, &math_mode);
    }
    if (appendix_open) {
        die("missing --myne:appendix_end in %s", f->rel);
    }
    f->appendix_tex = appendix_tex.s;
    f->tex = b.s ? b.s : xstrdup("");
}

static void *translate_worker(void *arg) {
    int *next = arg;
    for (;;) {
        pthread_mutex_lock(&translation_lock);
        int id = (*next)++;
        pthread_mutex_unlock(&translation_lock);
        if (id >= nfiles) {
            break;
        }
        if (files[id].lean) {
            translate_lean(&files[id], id == tex_root_index);
        }
    }
    return NULL;
}

void translate_parallel(void) {
    int next = 0;
    pthread_t threads[4];
    int count = nfiles < 4 ? nfiles : 4;
    for (int i = 0; i < count; i++) {
        pthread_create(&threads[i], NULL, translate_worker, &next);
    }
    for (int i = 0; i < count; i++) {
        pthread_join(threads[i], NULL);
    }
}

