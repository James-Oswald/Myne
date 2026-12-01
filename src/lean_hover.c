#include "myne_internal.h"

typedef struct {
    size_t start, end, order;
    char *text;
    int tactic;
} HoverHint;

typedef struct {
    HoverHint *hints;
    size_t len, cap;
} HoverFile;

static HoverFile hover_files[MAX_FILES];

void lean_hover_clear(void) {
    for (int file = 0; file < nfiles; file++) {
        HoverFile *entries = &hover_files[file];
        for (size_t i = 0; i < entries->len; i++) free(entries->hints[i].text);
        free(entries->hints);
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

/* These records come from the separate helper output file, not Lean stdout. */
void lean_hover_parse_line(char *line, int file) {
    char *data = line + sizeof("MYNE_HOVER\t") - 1;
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
    size_t start, end;
    if (!read_offset(&data, &start) || !read_offset(&data, &end) || end <= start || !*data)
        return;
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
    HoverFile *entries = &hover_files[file];
    if (entries->len == entries->cap) {
        entries->cap = entries->cap ? entries->cap * 2 : 64;
        HoverHint *hints = realloc(entries->hints, entries->cap * sizeof(*hints));
        if (!hints) exit(2);
        entries->hints = hints;
    }
    entries->hints[entries->len] = (HoverHint){start, end, entries->len, decoded, tactic};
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
            free(b->text); /* The helper visits innermost elaborator nodes first. */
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
                       size_t *first, const char **type, const char **goals) {
    HoverFile *entries = &hover_files[file];
    while (*first < entries->len && entries->hints[*first].end <= pos) (*first)++;
    size_t best_type = (size_t)-1, best_tactic = (size_t)-1;
    *type = *goals = NULL;
    for (size_t i = *first; i < entries->len; i++) {
        const HoverHint *hint = &entries->hints[i];
        if (hint->start >= limit) break;
        if (hint->end > block_end || hint->end <= pos) continue;
        if (hint->start > pos) return hint->start;
        if (hint->end < limit) limit = hint->end;
        size_t width = hint->end - hint->start;
        if (hint->tactic && width < best_tactic) {
            *goals = hint->text;
            best_tactic = width;
        } else if (!hint->tactic && width < best_type) {
            *type = hint->text;
            best_type = width;
        }
    }
    return limit;
}
