#include "myne_internal.h"
#include <stringzilla/utf8_runes.h>

typedef struct {
    char *slug, *number, *kind;
} RefTarget;

typedef struct {
    char *key;
    int target, captured, warned;
} RefLabel;

typedef struct {
    char *key;
    int clever, link;
} RefUse;

static RefTarget *ref_targets;
static RefLabel *ref_labels;
static RefUse *ref_uses;
static int nref_targets, nref_labels, nref_uses;
static int current_ref_target = -1;

static void reset_html_refs(void) {
    for (int i = 0; i < nref_targets; i++) {
        free(ref_targets[i].slug);
        free(ref_targets[i].number);
        free(ref_targets[i].kind);
    }
    for (int i = 0; i < nref_labels; i++) free(ref_labels[i].key);
    for (int i = 0; i < nref_uses; i++) free(ref_uses[i].key);
    free(ref_targets);
    free(ref_labels);
    free(ref_uses);
    ref_targets = NULL;
    ref_labels = NULL;
    ref_uses = NULL;
    nref_targets = nref_labels = nref_uses = 0;
    current_ref_target = -1;
}

static int new_ref_target(const char *number, const char *kind) {
    int id = nref_targets++;
    ref_targets = realloc(ref_targets, (size_t)nref_targets * sizeof(*ref_targets));
    if (!ref_targets) abort();
    ref_targets[id] = (RefTarget){xstrdup(pages[current].slug), xstrdup(number), xstrdup(kind)};
    current_ref_target = id;
    return id;
}

static void add_ref_label(const char *key, int target, int captured) {
    if (!key || !*key || target < 0) return;
    for (int i = 0; i < nref_labels; i++) {
        if (!strcmp(ref_labels[i].key, key)) {
            if (ref_labels[i].target != target) {
                fprintf(stderr, "myne: warning: duplicate label %s\n", key);
            }
            return;
        }
    }
    ref_labels = realloc(ref_labels, (size_t)(nref_labels + 1) * sizeof(*ref_labels));
    if (!ref_labels) abort();
    ref_labels[nref_labels++] = (RefLabel){xstrdup(key), target, captured, 0};
}

static void ref_placeholder(Buf *b, const char *key, int clever, int link) {
    ref_uses = realloc(ref_uses, (size_t)(nref_uses + 1) * sizeof(*ref_uses));
    if (!ref_uses) abort();
    ref_uses[nref_uses] = (RefUse){xstrdup(key), clever, link};
    char marker[48];
    snprintf(marker, sizeof(marker), "@@MYNE_REF_%d@@", nref_uses++);
    add(b, marker);
}

void resolve_ref_buffer(Buf *body) {
    if (!body->s) return;
    Buf out = {0};
    const char *cursor = body->s, *hit;
    while ((hit = strstr(cursor, "@@MYNE_REF_"))) {
        addn(&out, cursor, hit - cursor);
        char *end = NULL;
        long use = strtol(hit + 11, &end, 10);
        if (end == hit + 11 || strncmp(end, "@@", 2) || use < 0 || use >= nref_uses) {
            addn(&out, hit, 11);
            cursor = hit + 11;
            continue;
        }
        RefUse *reference = &ref_uses[use];
        RefLabel *label = NULL;
        for (int i = 0; i < nref_labels; i++) {
            if (!strcmp(ref_labels[i].key, reference->key)) {
                label = &ref_labels[i];
                break;
            }
        }
        if (!label) {
            fprintf(stderr, "myne: warning: unresolved reference %s\n", reference->key);
            add(&out, "??");
        } else {
            RefTarget *target = &ref_targets[label->target];
            if (label->captured && !label->warned) {
                fprintf(stderr, "myne: warning: reference %s uses a declaration inside a captured block; use @label for a stable name\n",
                        reference->key);
                label->warned = 1;
            }
            if (reference->link) {
                add(&out, "<a href=\"");
                escape(&out, target->slug);
                add(&out, "#myne-target-");
                char id[32];
                snprintf(id, sizeof(id), "%d", label->target + 1);
                add(&out, id);
                add(&out, "\">");
            }
            if (reference->clever) {
                escape(&out, target->kind);
                ch(&out, ' ');
            }
            escape(&out, target->number);
            if (reference->link) add(&out, "</a>");
        }
        cursor = end + 2;
    }
    add(&out, cursor);
    free(body->s);
    *body = out;
}

static Bib *bib_lookup(const char *key) {
    for (int i = 0; i < nbibs; i++) {
        if (!strcmp(bibs[i].key, key)) {
            return &bibs[i];
        }
    }
    return NULL;
}

static char *field(const char *entry, const char *name) {
    size_t n = strlen(entry), len = strlen(name);
    for (size_t i = 0; i + len < n; i++) {
        if (i && (isalnum((unsigned char)entry[i - 1]) || entry[i - 1] == '_')) {
            continue;
        }
        if (strncasecmp(entry + i, name, len)) {
            continue;
        }
        size_t p = i + len;
        while (p < n && isspace((unsigned char)entry[p])) {
            p++;
        }
        if (p >= n || entry[p] != '=') {
            continue;
        }
        p++;
        while (p < n && isspace((unsigned char)entry[p])) {
            p++;
        }
        if (p >= n) {
            break;
        }
        char close = entry[p] == '{' ? '}' : entry[p] == '"' ? '"' : ',';
        if (close != ',') {
            p++;
        }
        size_t start = p;
        int depth = close == '}' ? 1 : 0;
        while (p < n) {
            if (close == '}') {
                if (entry[p] == '{') {
                    depth++;
                }
                if (entry[p] == '}' && !--depth) {
                    break;
                }
            } else if (entry[p] == close) {
                break;
            }
            p++;
        }
        char *v = slice(entry + start, p - start), *t = trim(v);
        if (t != v) {
            memmove(v, t, strlen(t) + 1);
        }
        return v;
    }
    return xstrdup("");
}

/* Parse the BibTeX fields needed for numbered HTML references. */
static void parse_bib(const char *rel) {
    char *path = join(basedir, rel), *s = read_all(path);
    free(path);
    if (!s) {
        die("cannot read bibliography %s", rel);
        return;
    }
    size_t n = strlen(s);
    for (size_t i = 0; i < n && nbibs < MAX_BIB;) {
        if (s[i] != '@') {
            i++;
            continue;
        }
        while (i < n && s[i] != '{') {
            i++;
        }
        if (i >= n) {
            break;
        }
        size_t k = ++i;
        while (i < n && s[i] != ',') {
            i++;
        }
        if (i >= n) {
            break;
        }
        char *key = slice(s + k, i - k), *clean = trim(key);
        if (clean != key) {
            memmove(key, clean, strlen(clean) + 1);
        }
        size_t start = ++i;
        int depth = 1;
        while (i < n && depth) {
            if (s[i] == '{') {
                depth++;
            }
            if (s[i] == '}') {
                depth--;
            }
            i++;
        }
        if (depth) {
            free(key);
            break;
        }
        if (!bib_lookup(key)) {
            char *entry = slice(s + start, i - start - 1);
            Bib *b = &bibs[nbibs++];
            b->key = key;
            b->author = field(entry, "author");
            b->title = field(entry, "title");
            b->editor = field(entry, "editor");
            b->venue = field(entry, "venue");
            if (!*b->venue) {
                free(b->venue);
                b->venue = field(entry, "journal");
            }
            if (!*b->venue) {
                free(b->venue);
                b->venue = field(entry, "booktitle");
            }
            if (!*b->venue) {
                free(b->venue);
                b->venue = field(entry, "publisher");
            }
            b->year = field(entry, "year");
            b->url = field(entry, "url");
            b->doi = field(entry, "doi");
            b->number = 0;
            free(entry);
        } else {
            free(key);
        }
    }
    free(s);
}

/* Bibliographies can come from the manifest or a TeX bibliography command. */
void load_bibliographies(int file_limit) {
    for (int i = 0; i < nbibcfg; i++) {
        parse_bib(bibcfg[i]);
    }
    for (int i = 0; i < file_limit; i++) {
        const char *s = files[i].data;
        size_t n = strlen(s), cursor = 0, start, limit;
        while (document_text_next(&files[i], n, &cursor, &start, &limit)) {
            for (size_t j = start; j < limit;) {
                if (s[j] == '%' && !tex_is_escaped(s, j)) {
                    while (j < limit && s[j] != '\n') j++;
                    continue;
                }
                size_t end;
                char *a = NULL;
                if (!bibliography_at(s, limit, j, &end, &a)) {
                    j++;
                    continue;
                }
                char *one = strtok(a, ",");
                while (one) {
                    char *ref = trim(one);
                    Buf b = {0};
                    add(&b, ref);
                    if (!ends(ref, ".bib")) add(&b, ".bib");
                    char *path = path_from(files[i].rel, b.s), *rel = project_rel(path);
                    if (rel && access(path, R_OK) == 0) {
                        parse_bib(rel);
                    } else {
                        missing_bibliography(files[i].rel, s, j, ref, path);
                    }
                    free(path);
                    free(rel);
                    free(b.s);
                    one = strtok(NULL, ",");
                }
                free(a);
                j = end;
            }
        }
    }
}

static void escape_n(Buf *b, const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        switch (s[i]) {
        case '&':
            add(b, "&amp;");
            break;
        case '<':
            add(b, "&lt;");
            break;
        case '>':
            add(b, "&gt;");
            break;
        case '"':
            add(b, "&quot;");
            break;
        default:
            ch(b, s[i]);
        }
    }
}

void escape(Buf *b, const char *s) {
    escape_n(b, s, strlen(s));
}

/* Escape HTML while translating LaTeX's text quotation marks. */
void escape_latex_text(Buf *b, const char *s) {
    size_t n = strlen(s);
    for (size_t i = 0; i < n;) {
        if (i + 1 < n && s[i] == '`' && s[i + 1] == '`') {
            add(b, "&ldquo;");
            i += 2;
        } else if (i + 1 < n && s[i] == '\'' && s[i + 1] == '\'') {
            add(b, "&rdquo;");
            i += 2;
        } else {
            escape_n(b, s + i, 1);
            i++;
        }
    }
}

/* Preserve ordinary title text while resolving references in headings and
   navigation. Navigation labels render the number inside their existing link. */
void escape_latex_refs(Buf *b, const char *s, int link) {
    size_t n = strlen(s), start = 0;
    for (size_t i = 0; i < n;) {
        int clever = i + 5 <= n && !strncmp(s + i, "\\cref", 5);
        int plain = i + 4 <= n && !strncmp(s + i, "\\ref", 4);
        size_t name_end = i + (clever ? 5 : 4);
        if (s[i] == '\\' && (i == 0 || s[i - 1] != '\\') && (clever || plain) &&
            (name_end == n || !isalpha((unsigned char)s[name_end]))) {
            size_t p = name_end;
            char *arg = NULL;
            if (arg_at(s, n, &p, &arg)) {
                char *before = slice(s + start, i - start);
                escape_latex_text(b, before);
                free(before);
                ref_placeholder(b, trim(arg), clever, link);
                free(arg);
                i = start = p;
                continue;
            }
            free(arg);
        }
        i++;
    }
    escape_latex_text(b, s + start);
}

static char *slug(int id, const char *kind) {
    char tmp[80];
    snprintf(tmp, sizeof(tmp), "%s-%03d.html", kind, id);
    return xstrdup(tmp);
}

const char *heading_name(int type) {
    const char *names[] = {"introduction", "title", "part", "chapter", "section",
                           "subsection", "subsubsection", "paragraph"};
    return type >= 0 && type < (int)(sizeof(names) / sizeof(*names)) ? names[type] : "page";
}

static void set_statement_scope(const char *number) {
    snprintf(statement_scope, sizeof(statement_scope), "%s", number ? number : "");
    statement_number = 0;
}

static void number_heading(Buf *number, int type) {
    char value[64] = {0};
    if (type == 2) {
        chapter_active = 0;
        section_number = subsection_number = subsubsection_number = 0;
        set_statement_scope("");
    } else if (type == 3) {
        chapter_number++;
        chapter_active = 1;
        section_number = subsection_number = subsubsection_number = 0;
        snprintf(value, sizeof(value), "%d", chapter_number);
        set_statement_scope(value);
    } else if (type == 4) {
        section_number++;
        subsection_number = subsubsection_number = 0;
        if (chapter_active) {
            snprintf(value, sizeof(value), "%d.%d", chapter_number, section_number);
        } else {
            snprintf(value, sizeof(value), "%d", section_number);
        }
        set_statement_scope(value);
    } else if (type == 5) {
        subsection_number++;
        subsubsection_number = 0;
        if (chapter_active && section_number) {
            snprintf(value, sizeof(value), "%d.%d.%d", chapter_number, section_number,
                     subsection_number);
        } else if (chapter_active) {
            snprintf(value, sizeof(value), "%d.%d", chapter_number, subsection_number);
        } else if (section_number) {
            snprintf(value, sizeof(value), "%d.%d", section_number, subsection_number);
        } else {
            snprintf(value, sizeof(value), "%d", subsection_number);
        }
    } else if (type == 6) {
        subsubsection_number++;
        if (chapter_active && section_number) {
            snprintf(value, sizeof(value), "%d.%d.%d.%d", chapter_number, section_number,
                     subsection_number, subsubsection_number);
        } else if (chapter_active) {
            snprintf(value, sizeof(value), "%d.%d.%d", chapter_number, subsection_number,
                     subsubsection_number);
        } else if (section_number) {
            snprintf(value, sizeof(value), "%d.%d.%d", section_number, subsection_number,
                     subsubsection_number);
        } else {
            snprintf(value, sizeof(value), "%d.%d", subsection_number, subsubsection_number);
        }
    }
    if (*value) {
        add(number, value);
    }
}

static void next_statement_number(Buf *number) {
    char value[96];
    statement_number++;
    if (*statement_scope) {
        snprintf(value, sizeof(value), "%s.%d", statement_scope, statement_number);
    } else {
        snprintf(value, sizeof(value), "%d", statement_number);
    }
    add(number, value);
}

static void new_page(const char *title, int heading, const char *number) {
    if (npages >= MAX_PAGES) {
        die("too many pages");
        return;
    }
    if (heading == 2) {
        part++;
    }
    Page *p = &pages[npages];
    p->title = xstrdup(title);
    p->slug = npages ? slug(npages, heading_name(heading)) : xstrdup("index.html");
    p->number = number && *number ? xstrdup(number) : NULL;
    p->part = part;
    p->heading = heading;
    current = npages++;
}

static void inline_html(Buf *b, const char *s, size_t n, int depth);

/* BibTeX grouping braces protect capitalization; they are not printed. Keep math
   delimiters intact for the bundled KaTeX auto-renderer. */
static void bib_text_html(Buf *b, const char *s) {
    size_t n = strlen(s);
    for (size_t i = 0; i < n;) {
        if (s[i] == '$') {
            size_t start = i, delim = i + 1 < n && s[i + 1] == '$' ? 2 : 1;
            const char *end = finds(s + i + delim, n - i - delim, delim == 2 ? "$$" : "$");
            if (end) {
                i = (size_t)(end - s) + delim;
                escape_n(b, s + start, i - start);
                continue;
            }
        }
        if (s[i] == '\\' && i + 1 < n && (s[i + 1] == '(' || s[i + 1] == '[')) {
            const char *end = finds(s + i + 2, n - i - 2, s[i + 1] == '(' ? "\\)" : "\\]");
            if (end) {
                size_t start = i;
                i = (size_t)(end - s) + 2;
                escape_n(b, s + start, i - start);
                continue;
            }
        }
        if (s[i] == '{' || s[i] == '}') {
            i++;
            continue;
        }
        if (i + 1 < n && s[i] == '`' && s[i + 1] == '`') {
            add(b, "&ldquo;");
            i += 2;
            continue;
        }
        if (i + 1 < n && s[i] == '\'' && s[i + 1] == '\'') {
            add(b, "&rdquo;");
            i += 2;
            continue;
        }
        if (s[i] == '\\' && i + 1 < n) {
            char command = s[i + 1];
            const char *accent = command == '~' ? "\xcc\x83" : command == '\'' ? "\xcc\x81"
                                 : command == '`' ? "\xcc\x80" : command == '^' ? "\xcc\x82"
                                 : command == '"' ? "\xcc\x88" : NULL;
            if (accent) {
                i += 2;
                while (i < n && s[i] == '{') {
                    i++;
                }
                if (i < n && s[i] != '}') {
                    escape_n(b, s + i, 1);
                    i++;
                    add(b, accent);
                }
                continue;
            }
            if (strchr("&%_#{}$", command)) {
                escape_n(b, s + i + 1, 1);
                i += 2;
                continue;
            }
            if (!strncmp(s + i, "\\LaTeX", 6)) {
                add(b, "LaTeX");
                i += 6;
                continue;
            }
            if (!strncmp(s + i, "\\TeX", 4)) {
                add(b, "TeX");
                i += 4;
                continue;
            }
        }
        escape_n(b, s + i, 1);
        i++;
    }
}

static void bib_title_html(Buf *b, const Bib *entry) {
    const char *url = NULL;
    Buf doi_url = {0};
    if (!strncmp(entry->url, "https://", 8) || !strncmp(entry->url, "http://", 7)) {
        url = entry->url;
    } else if (*entry->doi) {
        const char *doi = entry->doi;
        if (!strncasecmp(doi, "https://doi.org/", 16)) {
            doi += 16;
        } else if (!strncasecmp(doi, "http://doi.org/", 15)) {
            doi += 15;
        } else if (!strncasecmp(doi, "doi:", 4)) {
            doi += 4;
        }
        if (!strpbrk(doi, " \t\r\n\"<>")) {
            add(&doi_url, "https://doi.org/");
            add(&doi_url, doi);
            url = doi_url.s;
        }
    }
    add(b, "<i>");
    if (url) {
        add(b, "<a href=\"");
        escape(b, url);
        add(b, "\">");
    }
    bib_text_html(b, entry->title);
    if (url) {
        add(b, "</a>");
    }
    add(b, "</i>");
    free(doi_url.s);
}

static int bib_name_separator(const char *s, size_t n, size_t i) {
    return i + 3 <= n && !strncasecmp(s + i, "and", 3) &&
           (i == 0 || isspace((unsigned char)s[i - 1])) &&
           (i + 3 == n || isspace((unsigned char)s[i + 3]));
}

static int bib_people_count(const char *s) {
    size_t n = strlen(s);
    int depth = 0, count = *s ? 1 : 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '{') depth++;
        else if (s[i] == '}' && depth) depth--;
        else if (!depth && bib_name_separator(s, n, i)) {
            count++;
            i += 2;
        }
    }
    return count;
}

/* BibTeX separates people with top-level "and" tokens. */
static int bib_people_html(Buf *b, const char *s) {
    size_t n = strlen(s), start = 0;
    int depth = 0, count = bib_people_count(s);
    if (count <= web_reference_et_al_after) {
        bib_text_html(b, s);
        return 0;
    }
    depth = 0;
    int shown = 0;
    for (size_t i = 0; i <= n && shown < web_reference_et_al_after; i++) {
        if (i < n && s[i] == '{') depth++;
        else if (i < n && s[i] == '}' && depth) depth--;
        if (i == n || (!depth && bib_name_separator(s, n, i))) {
            size_t end = i;
            while (start < end && isspace((unsigned char)s[start])) start++;
            while (end > start && isspace((unsigned char)s[end - 1])) end--;
            if (shown) add(b, ", ");
            char *person = slice(s + start, end - start);
            bib_text_html(b, person);
            free(person);
            shown++;
            i += i < n ? 2 : 0;
            start = i + 1;
        }
    }
    add(b, shown > 1 ? ", et al." : " et al.");
    return 1;
}

static void bib_reference_html(Buf *b, const Bib *entry, const char *separator) {
    int has_authors = *entry->author != 0;
    int editor_as_author = !has_authors && web_reference_editors && *entry->editor;
    int abbreviated_people = 0;
    if (has_authors) {
        abbreviated_people = bib_people_html(b, entry->author);
    } else if (editor_as_author) {
        abbreviated_people = bib_people_html(b, entry->editor);
        add(b, " (ed");
        if (bib_people_count(entry->editor) > 1) {
            ch(b, 's');
        }
        add(b, ".)");
    }
    if (has_authors || editor_as_author) {
        add(b, abbreviated_people && *separator == '.' ? separator + 1 : separator);
    }
    bib_title_html(b, entry);
    int abbreviated_editors = 0;
    if (web_reference_editors && *entry->editor && !editor_as_author &&
        (!web_reference_editors_only_without_authors || !has_authors)) {
        add(b, ". Edited by ");
        abbreviated_editors = bib_people_html(b, entry->editor);
    }
    if (web_reference_publication_venue && *entry->venue) {
        add(b, abbreviated_editors ? " " : ". ");
        bib_text_html(b, entry->venue);
    }
    add(b, " (");
    bib_text_html(b, entry->year);
    add(b, ")");
}

static void citation_number(Buf *b, const Bib *entry) {
    char tmp[32];
    snprintf(tmp, sizeof(tmp), "%d", entry->number);
    add(b, tmp);
}

static void cite_group_html(Buf *b, char *keys, int kind) {
    Bib *entries[MAX_BIB];
    int count = 0;
    for (char *key = strtok(keys, ","); key; key = strtok(NULL, ",")) {
        key = trim(key);
        Bib *entry = bib_lookup(key);
        if (!entry) {
            die("unknown citation %s", key);
            continue;
        }
        if (!entry->number) {
            entry->number = ++ncites;
        }
        if (count >= MAX_BIB) {
            die("too many citations in one group");
            break;
        }
        entries[count++] = entry;
    }
    if (!count) {
        return;
    }
    if (kind != CITE_MARKER) {
        for (int i = 0; i < count; i++) {
            if (i) add(b, "; ");
            const Bib *entry = entries[i];
            if (kind == CITE_TITLE) bib_title_html(b, entry);
            if (kind == CITE_TEXT || kind == CITE_AUTHOR) {
                const char *people = *entry->author ? entry->author
                                     : web_reference_editors ? entry->editor : "";
                bib_people_html(b, people);
            }
            if (kind == CITE_TEXT) ch(b, ' ');
            if (kind == CITE_YEAR) bib_text_html(b, entry->year);
            if (kind == CITE_TEXT || kind == CITE_YEAR_PAREN) {
                ch(b, '(');
                bib_text_html(b, entry->year);
                ch(b, ')');
            }
        }
        ch(b, ' ');
    }
    char anchor[32];
    snprintf(anchor, sizeof(anchor), "cite-%d", ++pages[current].citation_count);
    add(b, "<span class=citation id=\"");
    add(b, anchor);
    add(b, "\">[");
    for (int i = 0; i < count; i++) {
        if (i) add(b, ",");
        add(b, "<a href=\"#ref-");
        escape(b, entries[i]->key);
        add(b, "\">");
        citation_number(b, entries[i]);
        add(b, "</a>");
    }
    add(b, "]</span>");
    for (int i = 0; i < count; i++) {
        char note_id[64];
        snprintf(note_id, sizeof(note_id), "%s-note-%d", anchor, i + 1);
        Buf note = {0};
        add(&note, "<span class=reference-number>[");
        citation_number(&note, entries[i]);
        add(&note, "]</span> ");
        bib_reference_html(&note, entries[i], ", ");
        add(b, "<span class=\"sidenote reference-sidenote\" data-ref-number=\"");
        citation_number(b, entries[i]);
        add(b, "\" data-cite-anchor=\"");
        add(b, anchor);
        add(b, "\" data-note-id=\"");
        add(b, note_id);
        add(b, "\">");
        add(b, note.s);
        add(b, "</span>");
        add(&pages[current].notes, "<li class=reference-note data-note-id=\"");
        add(&pages[current].notes, note_id);
        add(&pages[current].notes, "\">");
        add(&pages[current].notes, note.s);
        add(&pages[current].notes, "</li>");
        free(note.s);
    }
}

/* Return the kind and end offset for a list environment marker at offset i. */
static int list_marker(const char *s, size_t n, size_t i, size_t *after, int *begin) {
    static const char *starts[] = {"\\begin{itemize}", "\\begin{enumerate}"};
    static const char *ends[] = {"\\end{itemize}", "\\end{enumerate}"};
    for (int kind = 0; kind < 2; kind++) {
        size_t len = strlen(starts[kind]);
        if (i + len <= n && !memcmp(s + i, starts[kind], len)) {
            *after = i + len;
            *begin = 1;
            return kind + 1;
        }
        len = strlen(ends[kind]);
        if (i + len <= n && !memcmp(s + i, ends[kind], len)) {
            *after = i + len;
            *begin = 0;
            return kind + 1;
        }
    }
    return 0;
}

/* Find the matching end while accounting for nested itemize/enumerate lists. */
static size_t list_end(const char *s, size_t n, size_t start, int outer_kind) {
    int stack[64], depth = 1;
    stack[0] = outer_kind;
    for (size_t i = start; i < n;) {
        if (s[i] == '%' && (i == 0 || s[i - 1] != '\\')) {
            while (i < n && s[i] != '\n') {
                i++;
            }
            continue;
        }
        size_t after;
        int begin;
        int kind = list_marker(s, n, i, &after, &begin);
        if (!kind) {
            i++;
            continue;
        }
        if (begin) {
            if (depth < (int)(sizeof(stack) / sizeof(stack[0]))) {
                stack[depth++] = kind;
            }
        } else if (depth > 0 && stack[depth - 1] == kind) {
            depth--;
            if (!depth) {
                return i;
            }
        }
        i = after;
    }
    return n;
}

static void inline_html(Buf *b, const char *s, size_t n, int depth);

/* Render list items separately so their inline content can use the normal
   TeX/HTML conversion, including nested lists. */
static void list_html(Buf *b, const char *s, size_t n, int kind, int depth) {
    int stack[64], nested = 0, in_item = 0;
    size_t item_start = 0;
    stack[0] = kind;
    add(b, kind == 1 ? "<ul>" : "<ol>");
    for (size_t i = 0; i < n;) {
        if (s[i] == '%' && (i == 0 || s[i - 1] != '\\')) {
            while (i < n && s[i] != '\n') {
                i++;
            }
            continue;
        }
        size_t after;
        int begin;
        int marker_kind = list_marker(s, n, i, &after, &begin);
        if (marker_kind) {
            if (begin) {
                if (nested < (int)(sizeof(stack) / sizeof(stack[0])) - 1) {
                    stack[++nested] = marker_kind;
                }
            } else if (nested > 0 && stack[nested] == marker_kind) {
                nested--;
            }
            i = after;
            continue;
        }
        if (!nested && i + 5 <= n && !memcmp(s + i, "\\item", 5) &&
            (i + 5 == n || !isalpha((unsigned char)s[i + 5]))) {
            if (in_item) {
                inline_html(b, s + item_start, i - item_start, depth + 1);
                add(b, "</li>");
            }
            in_item = 1;
            i += 5;
            while (i < n && (s[i] == ' ' || s[i] == '\t')) {
                i++;
            }
            item_start = i;
            add(b, "<li>");
            continue;
        }
        i++;
    }
    if (in_item) {
        inline_html(b, s + item_start, n - item_start, depth + 1);
        add(b, "</li>");
    } else {
        /* Preserve any content in a malformed list without inventing items. */
        inline_html(b, s, n, depth + 1);
    }
    add(b, kind == 1 ? "</ul>" : "</ol>");
}

/* Backtick spans are literal, even when they contain Markdown links. While
   scanning a label, skip the same spans without emitting them yet. */
static size_t doc_code_html(Buf *b, const char *s, size_t n, int tex_quotes) {
    size_t ticks = 1;
    while (ticks < n && s[ticks] == '`') ticks++;
    if (tex_quotes && ticks == 2) {
        add(b, "&ldquo;");
        return ticks;
    }
    for (size_t i = ticks; i < n;) {
        if (s[i] == '\n' && ticks < 3) break;
        if (s[i] != '`') {
            i++;
            continue;
        }
        size_t end = i + 1;
        while (end < n && s[end] == '`') end++;
        if (end - i == ticks) {
            if (b) {
                add(b, "<code>");
                escape_n(b, s + ticks, i - ticks);
                add(b, "</code>");
            }
            return end;
        }
        i = end;
    }
    if (b) addn(b, s, ticks);
    return ticks;
}

/* Accept web links only. Mathlib also uses e.g. [L/K](x) as mathematical
   notation, and imported comments must not introduce executable URLs. */
static size_t doc_link_html(Buf *b, const char *s, size_t n) {
    size_t close = 1;
    while (close < n && s[close] != ']') {
        if (s[close] == '[') return 0;
        if (s[close] == '`') close += doc_code_html(NULL, s + close, n - close, 0);
        else close++;
    }
    if (close == 1 || close == n) return 0;
    size_t url = close + 1;
    /* Long links in Mathlib sometimes wrap before the opening parenthesis. */
    if (url < n && s[url] == '\r') url++;
    if (url < n && s[url] == '\n') {
        url++;
        while (url < n && (s[url] == ' ' || s[url] == '\t')) url++;
    }
    if (url == n || s[url] != '(') return 0;
    url++;
    size_t host;
    if (n - url >= 8 && !strncasecmp(s + url, "https://", 8)) host = url + 8;
    else if (n - url >= 7 && !strncasecmp(s + url, "http://", 7)) host = url + 7;
    else return 0;
    if (host == n || strchr("/?#", s[host])) return 0;

    /* Parentheses in a DOI or a Wikipedia article title belong to the URL. */
    size_t end = host, depth = 0;
    for (; end < n; end++) {
        unsigned char c = s[end];
        if (c <= ' ' || c == 127 || strchr("\"<>\\", c)) return 0;
        if (c == '(') depth++;
        if (c == ')') {
            if (!depth) break;
            depth--;
        }
    }
    if (end == host || end == n) return 0;
    add(b, "<a href=\"");
    escape_n(b, s + url, end - url);
    add(b, "\">");
    for (size_t i = 1; i < close;) {
        if (s[i] == '`') i += doc_code_html(b, s + i, close - i, 0);
        else escape_n(b, s + i++, 1);
    }
    add(b, "</a>");
    return end + 1;
}

typedef enum { PROSE, FORMATTED_HOVER, PLAIN_HOVER } InlineMode;

/* Displays and TeX environments provide their own vertical spacing. */
static int starts_block(const char *s, size_t n) {
    return (n >= 2 && !memcmp(s, "$$", 2)) ||
           (n > 6 && !memcmp(s, "\\begin", 6) && (s[6] == '{' || isspace((unsigned char)s[6])));
}

/* Plain Lean documentation shares links and code spans with document prose,
   but its contents must never be interpreted as TeX commands. */
static void render_inline(Buf *b, const char *s, size_t n, int depth, InlineMode mode) {
    if (depth > 16) {
        return;
    }
    int hover = mode == FORMATTED_HOVER;
    /* The buffer can already contain a heading, its anchor or an opening tag.
       Only text in this run can precede a paragraph break. */
    size_t prose_start = b->n;
    for (size_t i = 0; i < n;) {
        if (s[i] == '`') {
            i += doc_code_html(b, s + i, n - i, mode != PLAIN_HOVER);
            continue;
        }
        if (s[i] == '[' && (!i || (s[i - 1] != '!' && s[i - 1] != '\\'))) {
            size_t used = doc_link_html(b, s + i, n - i);
            if (used) {
                i += used;
                continue;
            }
        }
        if (mode == PLAIN_HOVER) {
            escape_n(b, s + i++, 1);
            continue;
        }
        if (s[i] == '%' && (i == 0 || s[i - 1] != '\\')) {
            while (i < n && s[i] != '\n') {
                i++;
            }
            continue;
        }
        if (s[i] == '$') {
            size_t k = i + 1;
            int display = k < n && s[k] == '$';
            if (display) {
                k++;
            }
            const char *end = finds(s + k, n - k, display ? "$$" : "$");
            if (end) {
                add(b, display ? "<div class=math>$$" : "<span class=math>$");
                escape_n(b, s + k, end - (s + k));
                add(b, display ? "$$</div>" : "$</span>");
                if (display) prose_start = b->n;
                i = (size_t)(end - s) + (display ? 2 : 1);
                continue;
            }
        }
        if (s[i] == '\\') {
            size_t name = i + 1;
            while (name < n && isalpha((unsigned char)s[name])) {
                name++;
            }
            if (name == i + 1) {
                if (i + 1 < n && s[i + 1] == '\\') {
                    add(b, "<br>");
                    i += 2;
                    continue;
                }
                if (i + 1 < n && strchr("%&_#{}$", s[i + 1])) {
                    escape_n(b, s + i + 1, 1);
                    i += 2;
                    continue;
                }
                i++;
                continue;
            }
            Citation cite;
            size_t after;
            if (tex_citation_at(s, n, i, &after, &cite)) {
                if (cite.before_len) {
                    render_inline(b, cite.before, cite.before_len, depth + 1, mode);
                    ch(b, ' ');
                }
                if (hover) {
                    ch(b, '[');
                    escape(b, cite.keys);
                    ch(b, ']');
                } else {
                    cite_group_html(b, cite.keys, cite.kind);
                }
                if (cite.after_len) {
                    add(b, ", ");
                    render_inline(b, cite.after, cite.after_len, depth + 1, mode);
                }
                free(cite.keys);
                i = after;
                continue;
            }
            char *cmd = slice(s + i + 1, name - i - 1);
            if (!strcmp(cmd, "and")) {
                add(b, " and ");
                i = name;
                while (i < n && isspace((unsigned char)s[i])) {
                    i++;
                }
                free(cmd);
                continue;
            }
            size_t p = name;
            char *arg = NULL;
            if (!strcmp(cmd, "includegraphics") && p < n && s[p] == '[') {
                while (p < n && s[p] != ']') {
                    p++;
                }
                if (p < n) {
                    p++;
                }
            }
            int has = arg_at(s, n, &p, &arg);
            /* A preview must never register labels, notes, or new page content. */
            if (hover && has && !strcmp(cmd, "footnote")) {
                add(b, " (");
                render_inline(b, arg, strlen(arg), depth + 1, mode);
                ch(b, ')');
            } else if (hover && has && (!strcmp(cmd, "label") || !strcmp(cmd, "bibliography") ||
                                        !strcmp(cmd, "includegraphics") || !strcmp(cmd, "begin"))) {
                /* Omit document-level commands in tooltip fragments. */
            } else if (has && !strcmp(cmd, "label")) {
                if (current_ref_target >= 0) {
                    add_ref_label(trim(arg), current_ref_target, 0);
                } else {
                    fprintf(stderr, "myne: warning: label %s has no numbered target\n", arg);
                }
            } else if (has && (!strcmp(cmd, "ref") || !strcmp(cmd, "cref"))) {
                ref_placeholder(b, trim(arg), !strcmp(cmd, "cref"), 1);
            } else if (has && (!strcmp(cmd, "textit") || !strcmp(cmd, "emph") ||
                               !strcmp(cmd, "textbf"))) {
                int bold = !strcmp(cmd, "textbf");
                add(b, bold ? "<strong>" : "<em>");
                render_inline(b, arg, strlen(arg), depth + 1, mode);
                add(b, bold ? "</strong>" : "</em>");
            } else if (has && !strcmp(cmd, "footnote")) {
                int number = ++nfoot;
                char marker[64], item[32];
                snprintf(marker, sizeof(marker), "<sup class=notemark>%d</sup>", number);
                add(b, marker);
                add(b, "<span class=sidenote>");
                add(b, marker);
                ch(b, ' ');
                inline_html(b, arg, strlen(arg), depth + 1);
                add(b, "</span>");
                /* Each page has its own list, shared with citation notes. */
                snprintf(item, sizeof(item), "<li value=\"%d\">", number);
                add(&pages[current].notes, item);
                inline_html(&pages[current].notes, arg, strlen(arg), depth + 1);
                add(&pages[current].notes, "</li>");
            } else if (has && !strcmp(cmd, "begin") &&
                       (!strcmp(arg, "itemize") || !strcmp(arg, "enumerate"))) {
                int kind = !strcmp(arg, "itemize") ? 1 : 2;
                const char *end = s + list_end(s, n, p, kind);
                if (end == s + n) {
                    die("unclosed %s environment", arg);
                } else {
                    list_html(b, s + p, end - (s + p), kind, depth);
                    prose_start = b->n;
                    p = (size_t)(end - s) + strlen(kind == 1 ? "\\end{itemize}"
                                                              : "\\end{enumerate}");
                }
            } else if (has && !strcmp(cmd, "begin") && !strcmp(arg, "abstract")) {
                const char *end = finds(s + p, n - p, "\\end{abstract}");
                if (!end) {
                    die("unclosed abstract environment");
                } else {
                    char *contents = slice(s + p, end - (s + p));
                    char *trimmed = trim(contents);
                    add(&pages[0].body, "<section class=abstract><h2>Abstract</h2><p>");
                    int previous_page = current;
                    current = 0;
                    inline_html(&pages[0].body, trimmed, strlen(trimmed), depth + 1);
                    current = previous_page;
                    add(&pages[0].body, "</p></section>");
                    prose_start = b->n;
                    free(contents);
                    p = (size_t)(end - s) + strlen("\\end{abstract}");
                    while (p < n && isspace((unsigned char)s[p])) {
                        p++;
                    }
                }
            } else if (has && !strcmp(cmd, "includegraphics")) {
                add(b, "<img alt=\"\" src=\"");
                escape(b, arg);
                add(b, "\">");
            } else if (has && !strcmp(cmd, "bibliography")) {
                bib_page = current;
            } else if (!strcmp(cmd, "begin") && has && !strcmp(arg, "equation")) {
                const char *end = finds(s + p, n - p, "\\end{equation}");
                if (end) {
                    add(b, "<div class=math>$$");
                    escape_n(b, s + p, end - (s + p));
                    add(b, "$$</div>");
                    prose_start = b->n;
                    p = (size_t)(end - s) + 14;
                }
            }
            /* Unknown commands and their first braced argument are omitted. */
            i = has ? p : name;
            free(cmd);
            free(arg);
            continue;
        }
        if (isspace((unsigned char)s[i])) {
            size_t j = i;
            size_t lines = 0;
            while (j < n && isspace((unsigned char)s[j])) {
                if (s[j] == '\n') lines++;
                j++;
            }
            int leading = b->n == prose_start;
            if (!leading && lines > 1 && j < n && !starts_block(s + j, n - j)) {
                add(b, "<br><br>");
            } else if (b->n) {
                ch(b, ' ');
            }
            if (leading) prose_start = b->n;
            i = j;
            continue;
        }
        if (i + 1 < n && s[i] == '\'' && s[i + 1] == '\'') {
            add(b, "&rdquo;");
            i += 2;
            continue;
        }
        escape_n(b, s + i, 1);
        i++;
    }
}

static void inline_html(Buf *b, const char *s, size_t n, int depth) {
    render_inline(b, s, n, depth, PROSE);
}

int structural(const char *name) {
    const char *names[] = {"title",      "part",          "chapter",  "section",
                           "subsection", "subsubsection", "paragraph"};
    for (int i = 0; i < 7; i++) {
        if (!strcmp(name, names[i])) {
            return i + 1;
        }
    }
    return 0;
}


/* Structural commands split the document into navigable pages. */
static void text_html(const char *s) {
    if (current == 0 && ends(files[root_index].rel, ".tex")) {
        const char *begin = strstr(s, "\\begin{document}");
        if (begin) {
            const char *scan = s;
            while (scan < begin) {
                if (*scan == '%' && (scan == s || scan[-1] != '\\')) {
                    while (scan < begin && *scan != '\n') {
                        scan++;
                    }
                    continue;
                }
                if (*scan == '\\') {
                    const char *name = scan + 1;
                    while (name < begin && isalpha((unsigned char)*name)) {
                        name++;
                    }
                    size_t len = name - (scan + 1);
                    if ((len == 5 && !strncmp(scan + 1, "title", 5)) ||
                        (len == 6 && !strncmp(scan + 1, "author", 6))) {
                        size_t p = name - s;
                        char *arg = NULL;
                        if (arg_at(s, begin - s, &p, &arg)) {
                            char **target = len == 5 ? &doc_title : &doc_author;
                            free(*target);
                            *target = arg;
                            scan = s + p;
                            continue;
                        }
                    }
                    scan = name;
                    continue;
                }
                scan++;
            }
            s = begin + strlen("\\begin{document}");
            while (isspace((unsigned char)*s)) {
                s++;
            }
        }
    }
    size_t n = strlen(s), start = 0;
    for (size_t i = 0; i < n;) {
        if (s[i] == '%' && (i == 0 || s[i - 1] != '\\')) {
            while (i < n && s[i] != '\n') {
                i++;
            }
            continue;
        }
        if (s[i] == '\\') {
            size_t k = i + 1;
            while (k < n && isalpha((unsigned char)s[k])) {
                k++;
            }
            char *cmd = slice(s + i + 1, k - i - 1);
            int type = structural(cmd);
            if (!strcmp(cmd, "author")) {
                size_t p = k;
                char *arg = NULL;
                if (arg_at(s, n, &p, &arg)) {
                    inline_html(&pages[current].body, s + start, i - start, 0);
                    free(doc_author);
                    doc_author = arg;
                    i = p;
                    start = i;
                    free(cmd);
                    continue;
                }
            }
            if (!strcmp(cmd, "appendix")) {
                inline_html(&pages[current].body, s + start, i - start, 0);
                Buf number = {0};
                number_heading(&number, 2);
                new_page("Appendix", 2, number.s);
                free(number.s);
                i = k;
                start = i;
                free(cmd);
                continue;
            }
            if (type) {
                size_t p = k;
                char *arg = NULL;
                if (arg_at(s, n, &p, &arg)) {
                    inline_html(&pages[current].body, s + start, i - start, 0);
                    if (type == 1) {
                        free(doc_title);
                        doc_title = xstrdup(arg);
                    } else {
                        Buf number = {0};
                        number_heading(&number, type);
                        if (type >= 2 && type <= page_heading_level) {
                            new_page(arg, type, number.s);
                            if (number.n) {
                                int target = new_ref_target(number.s, heading_name(type));
                                char anchor[64];
                                snprintf(anchor, sizeof(anchor), "<span id=\"myne-target-%d\"></span>",
                                         target + 1);
                                add(&pages[current].body, anchor);
                            } else {
                                current_ref_target = -1;
                            }
                        } else {
                            int toc_heading = web_table_of_contents &&
                                              type == pages[current].heading + 1;
                            int toc_id = ++pages[current].toc_count;
                            char tag[64];
                            int level = type - page_heading_level + 1;
                            if (level < 2) {
                                level = 2;
                            } else if (level > 6) {
                                level = 6;
                            }
                            if (toc_heading) {
                                snprintf(tag, sizeof(tag), "<h%d id=\"page-heading-%d\">", level,
                                         toc_id);
                                add(&pages[current].toc, "<li><a href=\"#page-heading-");
                                char id[16];
                                snprintf(id, sizeof(id), "%d", toc_id);
                                add(&pages[current].toc, id);
                                add(&pages[current].toc, "\">");
                                if (number.n) {
                                    add(&pages[current].toc, "<span class=heading-number>");
                                    escape(&pages[current].toc, number.s);
                                    add(&pages[current].toc, "</span> ");
                                }
                                escape_latex_refs(&pages[current].toc, arg, 0);
                                add(&pages[current].toc, "</a></li>");
                            } else {
                                pages[current].toc_count--;
                                snprintf(tag, sizeof(tag), "<h%d>", level);
                            }
                            int target = number.n ? new_ref_target(number.s, heading_name(type)) : -1;
                            if (target >= 0) {
                                char anchor[64];
                                snprintf(anchor, sizeof(anchor), "<span id=\"myne-target-%d\"></span>",
                                         target + 1);
                                add(&pages[current].body, anchor);
                            }
                            add(&pages[current].body, tag);
                            if (number.n) {
                                add(&pages[current].body, "<span class=heading-number>");
                                escape(&pages[current].body, number.s);
                                add(&pages[current].body, "</span> ");
                            }
                            inline_html(&pages[current].body, arg, strlen(arg), 0);
                            snprintf(tag, sizeof(tag), "</h%d>", level);
                            add(&pages[current].body, tag);
                        }
                        free(number.s);
                    }
                    free(arg);
                    i = p;
                    start = i;
                    free(cmd);
                    continue;
                }
            }
            free(cmd);
        }
        i++;
    }
    inline_html(&pages[current].body, s + start, n - start, 0);
}


typedef struct {
    int file;
    size_t origin, end, first;
    size_t value, start;
} CodeHover;

static void code_text(Buf *b, const char *s, size_t start, size_t end,
                      const char *syntax_class, CodeHover *hover) {
    for (size_t i = start; i < end;) {
        HoverSpan span = {0};
        size_t next = end;
        if (hover->file >= 0) {
            next = lean_hover_pick(hover->file, hover->end, hover->origin + i,
                                   hover->origin + end, &hover->first, &span)
                       - hover->origin;
            if (span.value && (span.value != hover->value || s[i] == '\n' || s[i] == '\r')) {
                size_t p = i;
                while (p < next && isspace((unsigned char)s[p])) p++;
                if (p == next) span.value = 0;
            }
        }
        if (span.value != hover->value || span.start != hover->start) {
            if (hover->value) add(b, "</span>");
            if (span.value) {
                add(b, "<span class=lean-hint tabindex=\"0\"");
                char range[88];
                snprintf(range, sizeof(range), " data-lean-range=\"%zu %zu\"", span.start, span.end);
                add(b, range);
                lean_hover_attrs(b, hover->file, span.value, span.doc, span.binder);
                ch(b, '>');
            }
            hover->start = span.start;
            hover->value = span.value;
        }
        if (syntax_class) {
            add(b, "<span class=");
            add(b, syntax_class);
            ch(b, '>');
        }
        escape_n(b, s + i, next - i);
        if (syntax_class) add(b, "</span>");
        if (span.step_goals) {
            if (hover->value) add(b, "</span>");
            hover->value = 0;
            add(b, "<button type=button class=lean-step aria-expanded=false "
                   "aria-label=\"Proof state\" title=\"Show proof state\" data-lean-goals=\"");
            escape(b, span.step_goals);
            ch(b, '"');
            lean_hover_ranges(b, hover->file, " data-lean-goal-hints=\"", span.goal_ranges);
            add(b, "></button>");
        }
        i = next;
    }
}

static int lean_keyword(const char *s, size_t n) {
    if (lean_declaration_kind(s, n) != LEAN_CODE || lean_modifier(s, n)) return 1;

    /* Other Lean commands, term syntax and common tactics, sorted for binary search. */
    static const char *const words[] = {
        "#check", "#check_failure", "#eval", "#eval!", "#exit", "#guard", "#guard_expr",
        "#guard_msgs", "#print", "#reduce", "#synth", "#version", "#where", "#widget", "Prop",
        "Sort", "Type", "admit", "aesop", "aesop?", "all_goals", "apply", "apply?", "as",
        "assert!", "assumption", "at", "attribute", "axiom", "bif", "break", "builtin_initialize",
        "by", "by?", "by_cases", "by_contra", "by_contra!", "calc", "case", "cases", "cases'",
        "catch", "change", "classical", "clear", "coinductive", "coinductive_fixpoint", "congr",
        "constant", "constructor", "continue", "contradiction", "conv", "convert", "decide",
        "declare_syntax_cat", "decreasing_by", "deriving", "do", "done", "dsimp", "dsimp!",
        "dsimp?", "elab", "elab_rules", "else", "end", "erw", "exact", "exact?", "exact_mod_cast",
        "exacts", "example", "exfalso", "exists", "export", "ext", "extends", "fail",
        "field_simp", "finally", "first", "for", "forall", "from", "fun", "fun_cases",
        "fun_induction", "funext", "generalize", "grind", "guard", "guard_expr", "guard_target",
        "have", "haveI", "hiding", "if", "import", "in", "include", "include_str", "induction",
        "induction'", "inductive_fixpoint", "infer_instance", "infix", "infixl", "infixr",
        "initialize", "intro", "intros", "iterate", "let", "letI", "let_expr", "linarith",
        "macro", "macro_rules", "match", "match_expr", "matches", "meta", "module", "mut",
        "mutual", "namespace", "native_decide", "nlinarith", "nofun", "nomatch", "nonrec",
        "norm_cast", "norm_num", "notation", "obtain", "omega", "omit", "only", "open", "panic!",
        "partial_fixpoint", "postfix", "prefix", "prelude", "public", "push_cast", "push_neg",
        "rcases", "rec", "refine", "refine'", "rename_i", "renaming", "repeat", "return",
        "revert", "rfl", "ring", "ring_nf", "rintro", "run_cmd", "run_elab", "run_meta", "rw",
        "rw?", "rw_mod_cast", "section", "set_option", "show", "simp", "simp!", "simp?",
        "simp_all", "simp_all!", "simp_all?", "simpa", "simpa!", "simpa?", "solve_by_elim",
        "sorry", "specialize", "split", "subst", "suffices", "symm", "syntax", "tauto",
        "termination_by", "termination_by?", "then", "trace_state", "trivial", "try", "unfold",
        "universe", "universes", "unless", "unreachable!", "until", "use", "using", "variable",
        "variables", "where", "while", "with",
    };
    size_t lo = 0, hi = sizeof(words) / sizeof(*words);
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        int cmp = strncmp(s, words[mid], n);
        if (!cmp && !words[mid][n]) return 1;
        if (cmp > 0) lo = mid + 1;
        else hi = mid;
    }
    return 0;
}

/* Lean.isLetterLike and Lean.isSubScriptAlnum (Init/Meta/Defs.lean).
   Operators and binders can touch an identifier without a space. */
static int lean_unicode_identifier(sz_rune_t c) {
    return (c >= 0xc0 && c <= 0x17f && c != 0xd7 && c != 0xf7) ||
           (c >= 0x391 && c <= 0x3a9 && c != 0x3a0 && c != 0x3a3) ||
           (c >= 0x3b1 && c <= 0x3fb && c != 0x3bb) ||
           (c >= 0x1f00 && c <= 0x1ffe) || (c >= 0x2100 && c <= 0x214f) ||
           (c >= 0x1d49c && c <= 0x1d59f) || (c >= 0x2080 && c <= 0x2089) ||
           (c >= 0x2090 && c <= 0x209c) || (c >= 0x1d62 && c <= 0x1d6a) || c == 0x2c7c;
}

static size_t lean_code_token(const char *s, size_t n, size_t i, const char **syntax_class) {
    size_t j = lean_skip_non_doc(s, n, i);
    unsigned char c = s[i];
    if (j > i + 1) {
        *syntax_class = c == '/' || c == '-' ? "comment" : "str";
        /* Keep CRLF together outside a line comment's closing span. */
        if (c == '-' && s[j - 1] == '\r') j--;
        return j;
    }
    if (isdigit(c)) {
        while (j < n && isdigit((unsigned char)s[j])) j++;
        *syntax_class = "num";
        return j;
    }
    if (c >= 0x80) {
        sz_rune_t rune;
        size_t width = sz_rune_decode(s + i, s + n, &rune);
        if (!width) return j;
        j = i + width;
        if (rune == 0xab) { /* Escaped identifier «…» */
            const char *close = finds(s + j, n - j, "»");
            return close ? (size_t)(close - s) + strlen("»") : n;
        }
        if (!lean_unicode_identifier(rune)) {
            if (rune == 0x3bb || rune == 0x2200 || rune == 0x2203) *syntax_class = "kw"; /* λ ∀ ∃ */
            return j;
        }
    } else if (c == '#') {
        if (j == n || !isalpha((unsigned char)s[j])) return j;
    } else if (!isalpha(c) && c != '_') {
        return j;
    }
    while (j < n) {
        unsigned char next = s[j];
        if (next < 0x80) {
            if (!isalnum(next) && next != '_' && next != '\'' && next != '!' && next != '?') break;
            j++;
        } else {
            sz_rune_t rune;
            size_t width = sz_rune_decode(s + j, s + n, &rune);
            if (!width || !lean_unicode_identifier(rune)) break;
            j += width;
        }
    }
    /* A component of a qualified name, such as Example.abbrev, is not a command. */
    if ((!i || s[i - 1] != '.') && (j == n || s[j] != '.') && lean_keyword(s + i, j - i)) {
        *syntax_class = "kw";
    }
    return j;
}

/* Captures can contain several declarations and intervening commands. Stop
   before the next one, keeping its doc comment, attributes and indentation. */
static int lean_command_at(const char *s, size_t n, int indented) {
    if (!n) return 0;
    if ((n >= 2 && *s == '#' && isalpha((unsigned char)s[1])) ||
        (n >= 2 && !memcmp(s, "@[", 2)) || lean_doc_at(s, n, 0)) return 1;
    size_t len = 0;
    while (len < n && !isspace((unsigned char)s[len])) len++;
    if (lean_declaration_kind(s, len) || lean_modifier(s, len) ||
        (len == 7 && !memcmp(s, "example", 7))) return 1;
    if (indented) return 0;
    static const char *const commands[] = {
        "axiom", "constant", "namespace", "section", "end", "open", "export",
        "variable", "universe", "include", "omit", "attribute", "set_option", "notation",
        "infix", "infixl", "infixr", "prefix", "postfix", "syntax", "macro", "elab", "mutual"
    };
    for (size_t i = 0; i < sizeof(commands) / sizeof(*commands); i++) {
        if (len == strlen(commands[i]) && !memcmp(s, commands[i], len)) return 1;
    }
    return 0;
}

static size_t lean_proof_end(const char *s, size_t n, size_t start, size_t indent) {
    size_t i = start;
    while (i < n) {
        if (s[i] != '\n') {
            i = lean_skip_non_doc(s, n, i);
            continue;
        }
        size_t line = ++i;
        while (i < n && (s[i] == ' ' || s[i] == '\t')) i++;
        if (lean_command_at(s + i, n - i, i - line > indent)) break;
    }
    while (i > start && isspace((unsigned char)s[i - 1])) i--;
    return i;
}

typedef struct {
    int statement, depth, lets, match_type;
    size_t indent;
} ProofScan;

/* Follow the highlighter's tokens so strings, comments and quoted names
   stay opaque. A binder default or a let inside the type is not the proof. */
static int lean_proof_starts(ProofScan *scan, const char *s, size_t n,
                             size_t i, size_t j, const char *syntax_class) {
    if (strchr("([{", s[i])) scan->depth++;
    else if (scan->depth && strchr(")]}", s[i])) scan->depth--;
    if (scan->depth) return 0;
    if (syntax_class && !strcmp(syntax_class, "kw")) {
        size_t len = j - i;
        int kind = lean_declaration_kind(s + i, len);
        if (len == 7 && !memcmp(s + i, "example", 7)) kind = LEAN_THEOREM;
        /* Instances share theorem styling, but can implement operations. */
        if (len == 8 && !memcmp(s + i, "instance", 8)) kind = LEAN_DEF;
        if (kind) {
            scan->statement = kind >= LEAN_LEMMA;
            scan->lets = 0;
            scan->match_type = 0;
            size_t line = i;
            while (line && s[line - 1] != '\n') line--;
            scan->indent = 0;
            while (line + scan->indent < i && isspace((unsigned char)s[line + scan->indent]))
                scan->indent++;
        } else if (scan->statement && len == 5 && !memcmp(s + i, "match", 5)) {
            scan->match_type = 1;
        } else if (scan->statement && ((len == 3 && !memcmp(s + i, "let", 3)) ||
                                       (len == 4 && !memcmp(s + i, "have", 4)))) {
            scan->lets++;
        }
        return scan->statement && len == 5 && !memcmp(s + i, "where", 5);
    }
    if (!scan->statement) return 0;
    if (s[i] == ':' && i + 1 < n && s[i + 1] == '=') {
        if (!scan->lets) return 1;
        scan->lets--;
    }
    /* Equation-style proofs start with a pattern on its own line. */
    if (!scan->match_type && s[i] == '|' && i + 1 < n && isspace((unsigned char)s[i + 1])) {
        while (i && (s[i - 1] == ' ' || s[i - 1] == '\t')) i--;
        return i && s[i - 1] == '\n';
    }
    return 0;
}

static void close_code_hint(Buf *b, CodeHover *hover) {
    if (hover->value) add(b, "</span>");
    hover->value = 0;
}

static void code_html(const char *s, int segment) {
    CodeHover hover = {.file = -1};
    const char *untrimmed = s;
    while (isspace((unsigned char)*s)) s++;
    Buf *b = &pages[current].body;
    add(b, "<pre class=\"lean-code\"><code");
    size_t n = strlen(s);
    if (segs[segment].hover) {
        hover.file = segs[segment].file;
        hover.origin = segs[segment].source_offset + (size_t)(s - untrimmed);
        hover.end = hover.origin + n;
        hover.first = lean_hover_start(hover.file, hover.origin);
        if (formula_hover_enabled) lean_hover_apps(b, hover.file, hover.first, hover.end);
    }
    ch(b, '>');
    size_t proof_end = 0;
    ProofScan scan = {.statement = segs[segment].declaration_kind >= LEAN_LEMMA};
    for (size_t i = 0; i < n;) {
        if (proof_end && i >= proof_end) {
            close_code_hint(b, &hover);
            add(b, "</span>");
            proof_end = 0;
        }
        for (int j = 0; j < ndependency_nodes; j++) {
            if (dependency_nodes[j].segment == segment && dependency_nodes[j].offset == i) {
                add(b, "<span class=declaration-anchor id=\"decl-");
                char id[24];
                snprintf(id, sizeof(id), "%d", j + 1);
                add(b, id);
                add(b, "\"></span>");
            }
        }
        const char *syntax_class = NULL;
        size_t j = lean_code_token(s, n, i, &syntax_class);
        if (!proof_end && lean_proof_starts(&scan, s, n, i, j, syntax_class)) {
            proof_end = lean_proof_end(s, n, i, scan.indent);
            scan.statement = 0;
            close_code_hint(b, &hover);
            add(b, "<span class=lean-proof-summary data-text=\":= by ...\"></span>"
                   "<span class=lean-proof>");
            pages[current].has_proofs = 1;
        }
        code_text(b, s, i, j, syntax_class, &hover);
        i = j;
    }
    close_code_hint(b, &hover);
    if (proof_end) add(b, "</span>");
    add(b, "</code></pre>");
}

static int references_page(void) {
    int existing = bib_page >= 0 ? bib_page : npages - 1;
    if (npages == 1) {
        return existing;
    }
    int top_heading = page_heading_level;
    for (int i = 1; i < npages; i++) {
        if (!pages[i].appendix && !pages[i].appendix_group &&
            pages[i].heading < top_heading) {
            top_heading = pages[i].heading;
        }
    }
    if (existing > 0 && pages[existing].heading == top_heading &&
        (!strcasecmp(pages[existing].title, "References") ||
         !strcasecmp(pages[existing].title, "Bibliography"))) {
        pages[existing].references = 1;
        return existing;
    }
    if (npages >= MAX_PAGES) {
        die("too many pages");
        return -1;
    }
    int index = npages;
    for (int i = 1; i < npages; i++) {
        if (pages[i].appendix_group) {
            index = i;
            break;
        }
    }
    if (index < npages) {
        memmove(pages + index + 1, pages + index, (npages - index) * sizeof(Page));
    }
    memset(&pages[index], 0, sizeof(Page));
    npages++;
    Page *reference = &pages[index];
    reference->title = xstrdup("References");
    reference->slug = xstrdup("references.html");
    reference->heading = top_heading;
    reference->part = pages[index - 1].part + 1;
    reference->references = 1;
    for (int i = 0; i < ndependency_nodes; i++) {
        if (dependency_nodes[i].page >= index) {
            dependency_nodes[i].page++;
        }
    }
    if (current >= index) {
        current++;
    }
    if (bib_page >= index) {
        bib_page++;
    }
    return index;
}

static void append_references(void) {
    if (ncites == 0 && bib_page >= 0) {
        for (int i = 0; i < nbibs; i++) {
            bibs[i].number = ++ncites;
        }
    }
    if (ncites == 0) {
        return;
    }
    int page = references_page();
    if (page < 0) {
        return;
    }
    for (int i = 0; i < npages; i++) {
        if (i == page || !pages[i].body.s) {
            continue;
        }
        Buf linked = {0};
        const char *cursor = pages[i].body.s, *hit;
        while ((hit = strstr(cursor, "href=\"#ref-"))) {
            addn(&linked, cursor, hit - cursor);
            add(&linked, "href=\"");
            escape(&linked, pages[page].slug);
            add(&linked, "#ref-");
            cursor = hit + strlen("href=\"#ref-");
        }
        add(&linked, cursor);
        free(pages[i].body.s);
        pages[i].body = linked;
    }
    Buf *b = &pages[page].body;
    add(b, npages == 1 ? "<section class=references><h2>References</h2><ol>"
                       : "<section class=\"references standalone\"><ol>");
    for (int num = 1; num <= ncites; num++) {
        for (int i = 0; i < nbibs; i++) {
            if (bibs[i].number == num) {
                add(b, "<li id=\"ref-");
                escape(b, bibs[i].key);
                add(b, "\">");
                bib_reference_html(b, &bibs[i], ". ");
                add(b, "</li>");
            }
        }
    }
    add(b, "</ol></section>");
}


/* Apply literal replacements in manifest order before HTML parsing. */
static char *replace_map(const char *s) {
    char *current = xstrdup(s);
    for (int j = 0; j < nmaps; j++) {
        Buf out = {0};
        const char *p = current, *hit;
        size_t needle = strlen(maps[j].from);
        if (!needle) {
            continue;
        }
        while ((hit = finds(p, strlen(p), maps[j].from))) {
            addn(&out, p, hit - p);
            add(&out, maps[j].to);
            p = hit + needle;
        }
        add(&out, p);
        free(current);
        current = out.s;
    }
    return current;
}

void formatted_hover_html(Buf *b, const char *title, const char *body) {
    if (title && *title) {
        add(b, "<strong class=lean-doc-title>");
        escape_latex_refs(b, title, 1);
        add(b, "</strong>");
    }
    if (body && *body) {
        char *mapped = replace_map(body);
        render_inline(b, mapped, strlen(mapped), 0, FORMATTED_HOVER);
        free(mapped);
    }
}

void hover_doc_html(Buf *b, const char *text) {
    Buf title = {0}, body = {0};
    if (!lean_doc_hover(&title, &body, text)) {
        add(b, "<div class=lean-plain-doc>");
        render_inline(b, text, strlen(text), 0, PLAIN_HOVER);
        add(b, "</div>");
    } else {
        formatted_hover_html(b, title.s, body.s);
    }
    free(title.s);
    free(body.s);
}

static void human_review_badge(Buf *b, int statement, HumanReviewStatus status) {
    const char *values[] = {"not-recorded", "pending", "reviewed", "changes-requested"};
    const char *labels[] = {"Not recorded", "Pending", "Reviewed", "Changes requested"};
    add(b, "<span class=human-review-badge data-review-component=\"");
    add(b, statement ? "statement" : "proof");
    add(b, "\" data-review-status=\"");
    add(b, values[status]);
    add(b, "\">");
    add(b, statement ? "Statement review: " : "Proof review: ");
    add(b, labels[status]);
    add(b, "</span>");
}

static void human_review_html(Buf *b, const Segment *segment, int is_def) {
    if (!web_show_human_review || !(segment->statement_review || segment->proof_review)) return;
    add(b, "<span class=human-review>");
    if (segment->capture) {
        add(b, "<span class=human-review-scope>Review applies to the first declaration only.</span>");
    }
    human_review_badge(b, 1, segment->statement_review);
    if (!is_def) human_review_badge(b, 0, segment->proof_review);
    add(b, "</span>");
}

int render_html_document(void) {
    reset_html_refs();
    new_page("Introduction", 0, NULL);
    int appendix_group_created = 0;
    int appendix_number = 0;
    for (int i = 0; i < nsegs; i++) {
        if (segs[i].kind == SEG_BOX_OPEN) {
            const char *kind = segs[i].s;
            const char *sep = strchr(kind, '|');
            size_t kind_len = sep ? (size_t)(sep - kind) : strlen(kind);
            int is_def = kind_len == 3 && !memcmp(kind, "def", 3);
            int is_lemma = kind_len == 5 && !memcmp(kind, "lemma", 5);
            int is_theorem = kind_len == 7 && !memcmp(kind, "theorem", 7);
            int is_corollary = kind_len == 9 && !memcmp(kind, "corollary", 9);
            const char *heading = is_def       ? "Definition"
                                  : is_lemma   ? "Lemma"
                                  : is_theorem ? "Theorem"
                                  : is_corollary ? "Corollary"
                                               : "Code";
            const char *title = sep ? sep + 1 : heading;
            Buf number = {0};
            int target = -1;
            if (is_def || is_lemma || is_theorem || is_corollary) {
                next_statement_number(&number);
                target = new_ref_target(number.s, heading);
                add_ref_label(segs[i].label, target, 0);
                int code_segment = -1;
                for (int j = i + 1; j < nsegs && segs[j].kind != SEG_BOX_CLOSE; j++) {
                    if (segs[j].kind == SEG_CODE) {
                        code_segment = j;
                        break;
                    }
                }
                if (code_segment >= 0) {
                    const char *source = segs[code_segment].s;
                    size_t n = strlen(source);
                    size_t cursor = 0;
                    char *name;
                    while ((name = lean_next_name(source, n, &cursor))) {
                        add_ref_label(name, target, segs[i].capture);
                        free(name);
                    }
                }
            } else {
                current_ref_target = -1;
            }
            if (target >= 0) {
                char anchor[64];
                snprintf(anchor, sizeof(anchor), "<span id=\"myne-target-%d\"></span>",
                         target + 1);
                add(&pages[current].body, anchor);
            }
            int default_title = strlen(title) == kind_len && !strncasecmp(title, kind, kind_len);
            if (lean_hover_enabled && segs[i].capture) {
                Buf caption = {0};
                add(&caption, default_title ? heading : title);
                if (default_title && number.n) {
                    ch(&caption, ' ');
                    add(&caption, number.s);
                }
                segs[i].doc_name = caption.s;
            }
            if (lean_hover_enabled && !segs[i].hover) {
                /* Main-text hovers can still link to this block without binder hints. */
                char anchor[80];
                segs[i].page = current;
                snprintf(anchor, sizeof(anchor),
                         "<span class=declaration-anchor id=\"lean-block-%d\"></span>", i);
                add(&pages[current].body, anchor);
            }
            add(&pages[current].body, "<div class=\"lean-block ");
            addn(&pages[current].body, kind, kind_len);
            add(&pages[current].body, "\"><header>");
            if (is_def || is_lemma || is_theorem || is_corollary) {
                add(&pages[current].body, "<span class=statement-label>");
                add(&pages[current].body, heading);
                ch(&pages[current].body, ' ');
                escape(&pages[current].body, number.s);
                add(&pages[current].body, "</span>");
                if (!default_title) {
                    add(&pages[current].body, "<span class=statement-title> — ");
                    escape_latex_refs(&pages[current].body, title, 1);
                    add(&pages[current].body, "</span>");
                }
            } else {
                escape_latex_refs(&pages[current].body, title, 1);
            }
            free(number.s);
            human_review_html(&pages[current].body, &segs[i], is_def);
            add(&pages[current].body, "</header><div class=\"lean-doc\">");
        } else if (segs[i].kind == SEG_CODE) {
            add(&pages[current].body, "</div>");
            for (int j = 0; j < ndependency_nodes; j++) {
                if (dependency_nodes[j].segment == i) {
                    dependency_nodes[j].page = current;
                    free(dependency_nodes[j].slug);
                    dependency_nodes[j].slug = xstrdup(pages[current].slug);
                }
            }
            code_html(segs[i].s, i);
        } else if (segs[i].kind == SEG_BOX_CLOSE) {
            add(&pages[current].body, "</div>");
        } else if (segs[i].kind == SEG_APPENDIX_START) {
            if (!appendix_group_created) {
                new_page("Appendices", page_heading_level, NULL);
                pages[current].appendix_group = 1;
                appendix_group_created = 1;
            }
            Buf title = {0}, number = {0};
            char label[32];
            appendix_number++;
            int value = appendix_number;
            char reversed[32];
            int digits = 0;
            while (value > 0 && digits < (int)sizeof(reversed)) {
                value--;
                reversed[digits++] = (char)('A' + value % 26);
                value /= 26;
            }
            int pos = 0;
            while (digits > 0 && pos < (int)sizeof(label) - 1) {
                label[pos++] = reversed[--digits];
            }
            label[pos] = 0;
            add(&title, "Appendix: ");
            add(&title, segs[i].s);
            add(&number, label);
            set_statement_scope(label);
            new_page(title.s, page_heading_level, number.s);
            pages[current].appendix = 1;
            free(title.s);
            free(number.s);
        } else {
            char *mapped = replace_map(segs[i].s);
            text_html(mapped);
            free(mapped);
        }
    }
    if (failed) {
        return -1;
    }
    if (!doc_title) {
        doc_title = xstrdup(files[root_index].rel);
    }
    free(pages[0].title);
    pages[0].title = xstrdup(doc_title);
    if (doc_author && *doc_author) {
        int previous_page = current;
        current = 0;
        add(&pages[0].byline, "<p class=authors>");
        char *trimmed = trim(doc_author);
        inline_html(&pages[0].byline, trimmed, strlen(trimmed), 0);
        add(&pages[0].byline, "</p>");
        current = previous_page;
    }
    if (lean_hover_enabled) lean_hover_render_docs();
    append_references();
    for (int i = 0; i < npages; i++) {
        resolve_ref_buffer(&pages[i].body);
        resolve_ref_buffer(&pages[i].byline);
        resolve_ref_buffer(&pages[i].notes);
    }
    return failed ? -1 : 0;
}
