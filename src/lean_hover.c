#include "myne_internal.h"

typedef struct {
    size_t start, end, order, doc;
    char *text;
    int tactic;
} HoverHint;

typedef struct {
    char *text;
    size_t line; /* With a nonzero line, text names the defining module. */
    int capture;
    unsigned char used[MAX_PAGES];
} HoverDoc;

typedef struct {
    char *module;
    HoverDoc *docs;
    size_t ndocs, doc_cap;
    HoverHint *hints;
    size_t len, cap;
} HoverFile;

static HoverFile hover_files[MAX_FILES];

void lean_hover_clear(void) {
    for (int file = 0; file < nfiles; file++) {
        HoverFile *entries = &hover_files[file];
        for (size_t i = 0; i < entries->len; i++) free(entries->hints[i].text);
        free(entries->hints);
        for (size_t i = 0; i < entries->ndocs; i++) free(entries->docs[i].text);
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
    if (errno || *end != '\t' || (size_t)offset != offset) return 0;
    *cursor = end + 1;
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

/* These records come from the separate helper output file, not Lean stdout. */
void lean_hover_parse_line(char *line, int file) {
    char *data = line + sizeof("MYNE_HOVER\t") - 1;
    HoverFile *entries = &hover_files[file];
    if (!strncmp(data, "module\t", 7)) {
        entries->module = decode(data + 7);
        return;
    }
    if (!strncmp(data, "doc\t", 4)) {
        data += 4;
        size_t row;
        if (!read_offset(&data, &row)) return;
        if (entries->ndocs == entries->doc_cap) {
            entries->doc_cap = entries->doc_cap ? entries->doc_cap * 2 : 32;
            entries->docs = realloc(entries->docs, entries->doc_cap * sizeof(*entries->docs));
            if (!entries->docs) exit(2);
        }
        entries->docs[entries->ndocs++] = (HoverDoc){decode(data), row, -1, {0}};
        return;
    }
    int tactic;
    if (!strncmp(data, "tactic\t", 7)) {
        tactic = 1;
        data += 7;
    } else if (!strncmp(data, "term\t", 5)) {
        tactic = 0;
        data += 5;
    } else {
        return;
    }
    size_t start, end, doc;
    if (!read_offset(&data, &start) || !read_offset(&data, &end) || end <= start ||
        !read_offset(&data, &doc) || doc > entries->ndocs || !*data)
        return;
    if (entries->len == entries->cap) {
        entries->cap = entries->cap ? entries->cap * 2 : 64;
        HoverHint *hints = realloc(entries->hints, entries->cap * sizeof(*hints));
        if (!hints) exit(2);
        entries->hints = hints;
    }
    entries->hints[entries->len] = (HoverHint){start, end, entries->len, doc, decode(data), tactic};
    entries->len++;
}

static int compare_hint(const void *left, const void *right) {
    const HoverHint *a = left, *b = right;
    if (a->start != b->start) return a->start < b->start ? -1 : 1;
    if (a->end != b->end) return a->end < b->end ? -1 : 1;
    if (a->tactic != b->tactic) return a->tactic - b->tactic;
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

void lean_hover_sort(int file) {
    HoverFile *entries = &hover_files[file];
    if (!entries->len) return;
    restore_line_endings(entries, files[file].data);
    qsort(entries->hints, entries->len, sizeof(*entries->hints), compare_hint);
    size_t keep = 1;
    for (size_t i = 1; i < entries->len; i++) {
        HoverHint *a = &entries->hints[keep - 1], *b = &entries->hints[i];
        if (a->start == b->start && a->end == b->end && a->tactic == b->tactic) {
            /* Keep the innermost type, even when only the outer node names a constant. */
            if (!a->doc) a->doc = b->doc;
            free(b->text);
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

/* Pick the most specific term and tactic independently. Return the next possible boundary. */
size_t lean_hover_pick(int file, size_t block_end, size_t pos, size_t limit,
                       size_t *first, HoverSpan *span) {
    HoverFile *entries = &hover_files[file];
    while (*first < entries->len && entries->hints[*first].end <= pos) (*first)++;
    size_t best_type = (size_t)-1, best_tactic = (size_t)-1;
    const HoverHint *term = NULL, *tactic = NULL;
    for (size_t i = *first; i < entries->len; i++) {
        const HoverHint *hint = &entries->hints[i];
        if (hint->start >= limit) break;
        if (hint->end > block_end || hint->end <= pos) continue;
        if (hint->start > pos) { limit = hint->start; break; }
        if (hint->end < limit) limit = hint->end;
        size_t width = hint->end - hint->start;
        if (hint->tactic && width < best_tactic) {
            tactic = hint;
            best_tactic = width;
        } else if (!hint->tactic && width < best_type) {
            term = hint;
            best_type = width;
        }
    }
    const HoverHint *range = term ? term : tactic;
    if (range) {
        span->start = range->start;
        span->end = range->end;
        span->doc = range->doc;
        span->type = term ? term->text : NULL;
        span->goals = tactic ? tactic->text : NULL;
    }
    return limit;
}

/* Resolve locations after all files (including cache hits) have been read.
   A declaration may be used before the book includes its defining chapter. */
static int capture_for(const HoverDoc *doc) {
    for (int i = 0; i < nsegs; i++) {
        const Segment *box = &segs[i];
        if (!box->capture || doc->line < box->first_line || doc->line > box->last_line)
            continue;
        const char *module = hover_files[box->file].module;
        if (module && !strcmp(module, doc->text)) return i;
    }
    return -1;
}

void lean_hover_doc_ref(Buf *b, int file, size_t id) {
    HoverDoc *doc = &hover_files[file].docs[id - 1];
    if (doc->line) {
        if (doc->capture == -1) doc->capture = capture_for(doc) + 1;
        if (!doc->capture) return;
    }
    doc->used[current] = 1;
    char attr[64];
    if (doc->line)
        snprintf(attr, sizeof(attr), " data-lean-doc=\"lean-group-%d\"", doc->capture);
    else
        snprintf(attr, sizeof(attr), " data-lean-doc=\"lean-doc-%d-%zu\"", file, id);
    add(b, attr);
}

/* Members with no local comment share the same formatted block on a page.
   Wait until all chapters have been rendered so later captures have titles. */
void lean_hover_render_docs(void) {
    for (int page = 0; page < npages; page++) {
        unsigned char emitted[MAX_SEGS] = {0};
        Buf *b = &pages[page].body;
        for (int file = 0; file < nfiles; file++) {
            HoverFile *entries = &hover_files[file];
            for (size_t i = 0; i < entries->ndocs; i++) {
                HoverDoc *doc = &entries->docs[i];
                if (!doc->used[page]) continue;
                char tag[80];
                if (doc->line) {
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
}
