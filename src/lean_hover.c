#include "myne_internal.h"

typedef struct {
    size_t start, end, order, doc, value;
    char *goals, *ranges;
    unsigned char tactic, binder, synthetic_head, application;
} HoverHint;

typedef struct {
    size_t doc;
    char *type, *expr, *type_ranges, *expr_ranges;
    unsigned char used[MAX_PAGES];
} HoverValue;

typedef struct {
    char *text, *module, *name;
    size_t line, alias;
    char *destination;
    int capture, resolved;
    unsigned char used[MAX_PAGES];
} HoverDoc;

typedef struct {
    char *module;
    HoverDoc *docs;
    size_t ndocs, doc_cap;
    HoverValue *values;
    size_t nvalues, value_cap;
    HoverHint *hints;
    size_t len, cap;
} HoverFile;

static HoverFile hover_files[MAX_FILES];

/* Insert destinations only after we know which declarations actually rendered. */
typedef struct {
    size_t offset;
    HoverDoc *doc;
} HoverLink;

static struct {
    HoverLink *links;
    size_t len, cap;
} pending[MAX_PAGES];

void lean_hover_clear(void) {
    for (int i = 0; i < npages; i++) free(pending[i].links);
    memset(pending, 0, sizeof(pending));
    for (int file = 0; file < nfiles; file++) {
        HoverFile *entries = &hover_files[file];
        for (size_t i = 0; i < entries->len; i++) {
            free(entries->hints[i].goals);
            free(entries->hints[i].ranges);
        }
        free(entries->hints);
        for (size_t i = 0; i < entries->nvalues; i++) {
            free(entries->values[i].type);
            free(entries->values[i].expr);
            free(entries->values[i].type_ranges);
            free(entries->values[i].expr_ranges);
        }
        free(entries->values);
        for (size_t i = 0; i < entries->ndocs; i++) {
            free(entries->docs[i].text);
            free(entries->docs[i].module);
            free(entries->docs[i].name);
            free(entries->docs[i].destination);
        }
        free(entries->docs);
        free(entries->module);
        *entries = (HoverFile){0};
    }
}

static int read_offset(char **cursor, size_t *value) {
    if (!isdigit((unsigned char)**cursor)) return 0;
    char *end;
    errno = 0;
    unsigned long long offset = strtoull(*cursor, &end, 10);
    if (errno || (*end && *end != '\t') || (size_t)offset != offset) return 0;
    *cursor = *end ? end + 1 : end;
    *value = (size_t)offset;
    return 1;
}

static char *decode(const char *data) {
    char *decoded = xstrdup(data), *write = decoded;
    while (*data) {
        char c = *data++;
        if (c == '\\' && *data) {
            c = *data++;
            if (c == 'n') c = '\n';
            else if (c == 'r') c = '\r';
            else if (c == 't') c = '\t';
        }
        *write++ = c;
    }
    *write = 0;
    return decoded;
}

static char *read_field(char **cursor) {
    char *s = *cursor;
    char *end = strchr(s, '\t');
    if (end) {
        *end = 0;
        *cursor = end + 1;
    } else {
        *cursor = s + strlen(s);
    }
    return *s ? decode(s) : NULL;
}

/* These records come from the separate helper output file, not Lean stdout. */
void lean_hover_parse_line(char *line, int file) {
    HoverFile *entries = &hover_files[file];
    if (!strncmp(line, "MYNE_MODULE\t", 12)) {
        entries->module = decode(line + 12);
        return;
    }
    char *data = line + sizeof("MYNE_HOVER\t") - 1;
    if (!strncmp(data, "doc\t", 4) || !strcmp(data, "local")) {
        HoverDoc doc = {.capture = -1};
        if (*data == 'd') {
            data += 4;
            if (!read_offset(&data, &doc.line)) return;
            char *name = strchr(data, '\t');
            if (!name) return;
            *name++ = 0;
            char *comment = strchr(name, '\t');
            if (!comment) return;
            *comment++ = 0;
            doc.module = decode(data);
            doc.name = decode(name);
            if (*comment) doc.text = decode(comment);
        }
        if (entries->ndocs == entries->doc_cap) {
            entries->doc_cap = entries->doc_cap ? entries->doc_cap * 2 : 32;
            entries->docs = realloc(entries->docs, entries->doc_cap * sizeof(*entries->docs));
            if (!entries->docs) exit(2);
        }
        entries->docs[entries->ndocs++] = doc;
        return;
    }
    if (!strncmp(data, "value\t", 6)) {
        data += 6;
        size_t doc;
        if (!read_offset(&data, &doc) || doc > entries->ndocs) return;
        if (entries->nvalues == entries->value_cap) {
            entries->value_cap = entries->value_cap ? 2 * entries->value_cap : 64;
            entries->values = realloc(entries->values, entries->value_cap * sizeof(*entries->values));
            if (!entries->values) exit(2);
        }
        HoverValue *v = &entries->values[entries->nvalues++];
        *v = (HoverValue){.doc = doc};
        v->type = read_field(&data);
        v->expr = read_field(&data);
        v->type_ranges = read_field(&data);
        v->expr_ranges = read_field(&data);
        return;
    }
    int tactic = 0, binder = 0, synthetic_head = 0, application = 0;
    if (!strncmp(data, "tactic\t", 7)) {
        tactic = 1;
        data += 7;
    } else if (!strncmp(data, "term\t", 5)) {
        data += 5;
    } else if (!strncmp(data, "app\t", 4)) {
        application = 1;
        data += 4;
    } else if (!strncmp(data, "head\t", 5)) {
        synthetic_head = 1;
        data += 5;
    } else if (!strncmp(data, "binder\t", 7)) {
        binder = 1;
        data += 7;
    } else {
        return;
    }
    size_t start, end, value;
    if (!read_offset(&data, &start) || !read_offset(&data, &end) || end <= start ||
        !read_offset(&data, &value) || value > entries->nvalues ||
        (tactic ? !*data : !value))
        return;
    if (entries->len == entries->cap) {
        entries->cap = entries->cap ? entries->cap * 2 : 64;
        HoverHint *hints = realloc(entries->hints, entries->cap * sizeof(*hints));
        if (!hints) exit(2);
        entries->hints = hints;
    }
    HoverHint *hint = &entries->hints[entries->len];
    *hint = (HoverHint){
        .start = start, .end = end, .order = entries->len, .value = value,
        .tactic = tactic, .binder = binder, .synthetic_head = synthetic_head,
        .application = application,
    };
    if (tactic) {
        hint->goals = read_field(&data);
        hint->ranges = read_field(&data);
    } else {
        hint->doc = entries->values[value - 1].doc;
    }
    entries->len++;
}

static int compare_hint(const void *left, const void *right) {
    const HoverHint *a = left, *b = right;
    if (a->start != b->start) return a->start < b->start ? -1 : 1;
    if (a->end != b->end) return a->end < b->end ? -1 : 1;
    if (a->tactic != b->tactic) return a->tactic - b->tactic;
    if (a->synthetic_head != b->synthetic_head) return a->synthetic_head - b->synthetic_head;
    return (a->order > b->order) - (a->order < b->order);
}

/* Lean's frontend normalizes CRLF to LF. Translate its UTF-8 offsets back to
 * the byte offsets in the exact snapshot Myne rendered. */
static size_t raw_offset(size_t normalized, const size_t *removed, size_t count) {
    size_t lo = 0, hi = count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (removed[mid] < normalized) lo = mid + 1;
        else hi = mid;
    }
    return normalized + lo;
}

static void restore_line_endings(HoverFile *entries, const char *source) {
    size_t count = 0, cap = 0, *removed = NULL;
    for (const char *p = source; (p = strstr(p, "\r\n")); p += 2) {
        if (count == cap) {
            cap = cap ? cap * 2 : 64;
            size_t *next = realloc(removed, cap * sizeof(*next));
            if (!next) exit(2);
            removed = next;
        }
        removed[count] = (size_t)(p - source) - count;
        count++;
    }
    for (size_t i = 0; i < entries->len && count; i++) {
        HoverHint *hint = &entries->hints[i];
        hint->start = raw_offset(hint->start, removed, count);
        hint->end = raw_offset(hint->end, removed, count);
    }
    free(removed);
}

static size_t canonical_doc(const HoverFile *entries, size_t id) {
    while (entries->docs[id - 1].alias) id = entries->docs[id - 1].alias;
    return id;
}

void lean_hover_sort(int file) {
    HoverFile *entries = &hover_files[file];
    if (!entries->len) return;
    restore_line_endings(entries, files[file].data);
    qsort(entries->hints, entries->len, sizeof(*entries->hints), compare_hint);
    size_t keep = 1;
    for (size_t i = 1; i < entries->len; i++) {
        HoverHint *a = &entries->hints[keep - 1], *b = &entries->hints[i];
        if (a->start == b->start && a->end == b->end && a->tactic == b->tactic) {
            a->application |= b->application;
            /* Keep the innermost expression and type together, even when
             * only the outer node names a constant. */
            if (a->binder && b->binder && a->doc && b->doc && a->doc != b->doc) {
                /* Lean reports a field as both a local binder and a named
                 * projection. Only the projection has docs and a source line.
                 * For repeated local parameters keep the first binder. */
                size_t first = canonical_doc(entries, a->doc);
                size_t next = canonical_doc(entries, b->doc);
                if (!entries->docs[first - 1].name && entries->docs[next - 1].name)
                    entries->docs[first - 1].alias = next;
                else if (first != next)
                    entries->docs[next - 1].alias = first;
            } else if (!a->doc || (b->binder && !a->binder)) {
                a->doc = b->doc;
                a->binder = b->binder;
            }
            free(b->goals);
            free(b->ranges);
        } else {
            entries->hints[keep++] = *b;
        }
    }
    entries->len = keep;
}

size_t lean_hover_start(int file, size_t start) {
    HoverFile *entries = &hover_files[file];
    size_t lo = 0, hi = entries->len;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (entries->hints[mid].start < start) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

/* In "R a b" every visible character already belongs to a smaller term.
 * Keep the whole application's byte range and value for formula hovers.
 * Tactic arguments are outside the statement and can be very large. */
void lean_hover_apps(Buf *b, int file, size_t first, size_t end) {
    HoverFile *entries = &hover_files[file];
    size_t tactic_end = 0;
    int opened = 0;
    for (size_t i = first; i < entries->len; i++) {
        const HoverHint *hint = &entries->hints[i];
        if (hint->start >= end) break;
        if (hint->tactic && hint->end > tactic_end) tactic_end = hint->end;
        if (!hint->application || hint->end > end || hint->end <= tactic_end) continue;
        char data[88];
        if (!opened) {
            snprintf(data, sizeof(data), " data-lean-apps=\"%d", file);
            add(b, data);
            opened = 1;
        }
        snprintf(data, sizeof(data), " %zu %zu %zu", hint->start, hint->end, hint->value);
        add(b, data);
        entries->values[hint->value - 1].used[current] = 1;
    }
    if (opened) ch(b, '"');
}

/* Types cover a range. Proof states belong only at the end of a step. */
size_t lean_hover_pick(int file, size_t block_end, size_t pos, size_t limit,
                       size_t *first, HoverSpan *span) {
    HoverFile *entries = &hover_files[file];
    while (*first < entries->len && entries->hints[*first].end <= pos) (*first)++;
    size_t best_type = (size_t)-1;
    const HoverHint *term = NULL, *tactic = NULL;
    for (size_t i = *first; i < entries->len; i++) {
        const HoverHint *hint = &entries->hints[i];
        if (hint->start >= limit) break;
        if (hint->end > block_end || hint->end <= pos) continue;
        if (hint->start > pos) { limit = hint->start; break; }
        if (hint->end < limit) limit = hint->end;
        size_t width = hint->end - hint->start;
        if (hint->tactic) {
            /* At a shared end keep the outer step, e.g. the remaining
             * branches after "· exact h", not just the closed subgoal. */
            if (!tactic || hint->end < tactic->end) tactic = hint;
        } else if (width < best_type) {
            term = hint;
            best_type = width;
        }
    }
    if (term) {
        span->start = term->start;
        span->end = term->end;
        span->doc = term->doc;
        span->binder = term->binder;
        span->value = term->value;
    }
    if (tactic && tactic->end == limit) {
        span->step_goals = tactic->goals;
        span->goal_ranges = tactic->ranges;
    }
    return limit;
}

/* Resolve locations after all files (including cache hits) have been read.
   A declaration may be used before the book includes its defining chapter. */
static int box_for(const HoverDoc *doc, int capture) {
    if (!doc->line) return -1;
    for (int i = 0; i < nsegs; i++) {
        const Segment *box = &segs[i];
        if (box->kind != SEG_BOX_OPEN || (capture ? !box->capture : box->hover) ||
            doc->line < box->first_line || doc->line > box->last_line)
            continue;
        const char *module = hover_files[box->file].module;
        if (module && !strcmp(module, doc->module)) return i;
    }
    return -1;
}

static void lean_hover_doc_ref(Buf *b, int file, size_t id, int binder) {
    id = canonical_doc(&hover_files[file], id);
    HoverDoc *doc = &hover_files[file].docs[id - 1];
    if (binder && !doc->destination) {
        char anchor[64];
        snprintf(anchor, sizeof(anchor), "lean-def-%d-%zu", file, id);
        add(b, " id=\"");
        add(b, anchor);
        ch(b, '"');
        Buf url = {0};
        add(&url, pages[current].slug);
        ch(&url, '#');
        add(&url, anchor);
        doc->destination = url.s;
    } else if (!binder) {
        if (pending[current].len == pending[current].cap) {
            size_t cap = pending[current].cap ? 2 * pending[current].cap : 64;
            HoverLink *links = realloc(pending[current].links, cap * sizeof(*links));
            if (!links) exit(2);
            pending[current].links = links;
            pending[current].cap = cap;
        }
        pending[current].links[pending[current].len++] = (HoverLink){b->n, doc};
    }
    if (!doc->text) {
        if (!doc->line) return;
        if (doc->capture == -1) doc->capture = box_for(doc, 1) + 1;
        if (!doc->capture) return;
    }
    doc->used[current] = 1;
    char attr[64];
    if (!doc->text)
        snprintf(attr, sizeof(attr), " data-lean-doc=\"lean-group-%d\"", doc->capture);
    else
        snprintf(attr, sizeof(attr), " data-lean-doc=\"lean-doc-%d-%zu\"", file, id);
    add(b, attr);
}

/* Each triple gives a UTF-16 range and an earlier value in this file.
   Record which nested hovers the page needs, including those in goals. */
void lean_hover_ranges(Buf *b, int file, const char *attr, const char *ranges) {
    if (!ranges) return;
    HoverFile *entries = &hover_files[file];
    const char *p = ranges;
    while (*p) {
        unsigned long long id = 0;
        for (int i = 0; i < 3; i++) {
            if (*p++ != ' ' || !isdigit((unsigned char)*p)) return;
            char *end;
            id = strtoull(p, &end, 10);
            p = end;
        }
        if (!id || id > entries->nvalues) return;
        entries->values[id - 1].used[current] = 1;
    }
    char number[24];
    snprintf(number, sizeof(number), "%d", file);
    add(b, attr);
    add(b, number);
    add(b, ranges);
    ch(b, '"');
}

void lean_hover_attrs(Buf *b, int file, size_t value, size_t doc, int binder) {
    const HoverValue *v = &hover_files[file].values[value - 1];
    if (doc) lean_hover_doc_ref(b, file, doc, binder);
    if (v->expr) {
        add(b, " data-lean-expr=\"");
        escape(b, v->expr);
        ch(b, '"');
    }
    add(b, " data-lean-type=\"");
    if (v->type) escape(b, v->type);
    ch(b, '"');
    lean_hover_ranges(b, file, " data-lean-type-hints=\"", v->type_ranges);
    lean_hover_ranges(b, file, " data-lean-expr-hints=\"", v->expr_ranges);
}

/* Match imports by defining module and fully qualified name. Graph nodes
   cannot serve as targets here: pruning can remove a visible declaration. */
static const char *destination(HoverDoc *doc) {
    if (doc->destination || doc->resolved || !doc->module) return doc->destination;
    doc->resolved = 1;
    for (int i = 0; i < nfiles; i++) {
        HoverFile *file = &hover_files[i];
        if (!file->module || strcmp(doc->module, file->module)) continue;
        for (size_t j = 0; j < file->ndocs; j++) {
            const HoverDoc *other = &file->docs[j];
            if (other->destination && other->name && !strcmp(other->name, doc->name)) {
                doc->destination = xstrdup(other->destination);
                return doc->destination;
            }
        }
        int box = box_for(doc, 0);
        if (box >= 0) {
            char anchor[64];
            snprintf(anchor, sizeof(anchor), "#lean-block-%d", box);
            Buf url = {0};
            add(&url, pages[segs[box].page].slug);
            add(&url, anchor);
            doc->destination = url.s;
            return doc->destination;
        }
    }
    return NULL;
}

static void resolve_links(int page, Buf *body) {
    Buf out = {0};
    size_t start = 0;
    for (size_t i = 0; i < pending[page].len; i++) {
        HoverLink link = pending[page].links[i];
        const char *url = destination(link.doc);
        if (!url) continue;
        addn(&out, body->s + start, link.offset - start);
        add(&out, " data-lean-def=\"");
        escape(&out, url);
        ch(&out, '"');
        start = link.offset;
    }
    if (out.n) {
        addn(&out, body->s + start, body->n - start);
        free(body->s);
        *body = out;
    }
}

/* Members with no local comment share the same formatted block on a page.
   Wait until all chapters have been rendered so later captures have titles. */
void lean_hover_render_docs(void) {
    int saved = current;
    for (int page = 0; page < npages; page++) {
        current = page;
        unsigned char emitted[MAX_SEGS] = {0};
        Buf *b = &pages[page].body;
        /* Parents follow children in the records. A reverse pass emits each
           reachable value once, even when several states share its type. */
        for (int file = 0; file < nfiles; file++) {
            HoverFile *entries = &hover_files[file];
            for (size_t id = entries->nvalues; id; id--) {
                HoverValue *v = &entries->values[id - 1];
                if (!v->used[page]) continue;
                char tag[80];
                snprintf(tag, sizeof(tag), "<template id=\"lean-value-%d-%zu\"", file, id);
                add(b, tag);
                lean_hover_attrs(b, file, id, v->doc, 0);
                add(b, "></template>");
            }
        }
        resolve_links(page, b);
        for (int file = 0; file < nfiles; file++) {
            HoverFile *entries = &hover_files[file];
            for (size_t i = 0; i < entries->ndocs; i++) {
                HoverDoc *doc = &entries->docs[i];
                if (!doc->used[page]) continue;
                char tag[80];
                if (!doc->text) {
                    int index = doc->capture - 1;
                    if (emitted[index]) continue;
                    emitted[index] = 1;
                    const Segment *box = &segs[index];
                    snprintf(tag, sizeof(tag), "<template id=\"lean-group-%d\">", doc->capture);
                    add(b, tag);
                    formatted_hover_html(b, box->doc_name, box->capture_body);
                } else {
                    snprintf(tag, sizeof(tag), "<template id=\"lean-doc-%d-%zu\">", file, i + 1);
                    add(b, tag);
                    hover_doc_html(b, doc->text);
                }
                add(b, "</template>");
            }
        }
    }
    current = saved;
}
