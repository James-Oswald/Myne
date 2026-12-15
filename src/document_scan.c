#include "myne_internal.h"

/* Shared lexical scanning for source discovery, bibliography collection,
   and rendered document text. This deliberately does not elaborate Lean. */

/* Read a balanced brace argument, preserving nested groups. */
int arg_at(const char *s, size_t n, size_t *pos, char **arg) {
    size_t i = *pos;
    while (i < n && isspace((unsigned char)s[i])) {
        i++;
    }
    if (i >= n || s[i] != '{') {
        return 0;
    }
    size_t start = ++i;
    int depth = 1;
    while (i < n && depth) {
        if (s[i] == '\\' && i + 1 < n) {
            i += 2;
            continue;
        }
        if (s[i] == '{') {
            depth++;
        }
        if (s[i] == '}') {
            depth--;
        }
        i++;
    }
    if (depth) {
        return 0;
    }
    *arg = slice(s + start, i - start - 1);
    *pos = i;
    return 1;
}

int tex_is_escaped(const char *s, size_t i) {
    size_t slashes = 0;
    while (i && s[i - 1] == '\\') {
        slashes++;
        i--;
    }
    return slashes % 2;
}

int bibliography_at(const char *s, size_t n, size_t i, size_t *end, char **arg) {
    const char command[] = "\\bibliography";
    size_t len = sizeof(command) - 1;
    if (i + len > n || memcmp(s + i, command, len) || tex_is_escaped(s, i)) {
        return 0;
    }
    size_t pos = i + len;
    if (!arg_at(s, n, &pos, arg)) return 0;
    *end = pos;
    return 1;
}

/* A document comment is different from ordinary comments and string literals. */
int lean_doc_at(const char *s, size_t n, size_t i) {
    return i + 3 <= n && s[i] == '/' && s[i + 1] == '-' &&
           (s[i + 2] == '!' || s[i + 2] == '-');
}

static size_t lean_comment_close(const char *s, size_t n, size_t begin) {
    int nesting = 1;
    for (size_t i = begin; i + 1 < n;) {
        if (s[i] == '/' && s[i + 1] == '-') {
            nesting++;
            i += 2;
        } else if (s[i] == '-' && s[i + 1] == '/') {
            if (!--nesting) return i;
            i += 2;
        } else {
            i++;
        }
    }
    return n;
}

size_t lean_doc_close(const char *s, size_t n, size_t i) {
    return lean_comment_close(s, n, i + 3);
}

/* Advance past non-document lexical tokens without mistaking embedded text
   for a document comment or appendix directive. This is not a Lean parser. */
size_t lean_skip_non_doc(const char *s, size_t n, size_t i) {
    if (i + 1 < n && s[i] == '-' && s[i + 1] == '-') {
        while (i < n && s[i] != '\n') i++;
        return i;
    }
    if (i + 1 < n && s[i] == '/' && s[i + 1] == '-') {
        size_t close = lean_comment_close(s, n, i + 2);
        return close < n ? close + 2 : n;
    }
    if (s[i] == '\'' && i + 2 < n) {
        size_t end = i + 1;
        if (s[end] == '\\' && end + 1 < n) {
            end += 2;
        } else {
            end++;
            while (end < n && ((unsigned char)s[end] & 0xc0) == 0x80) end++;
        }
        if (end < n && s[end] == '\'') return end + 1;
    }
    if (s[i] == '"') {
        i++;
        while (i < n) {
            if (s[i] == '\\' && i + 1 < n) i += 2;
            else if (s[i++] == '"') break;
        }
        return i;
    }
    if (s[i] == 'r') {
        size_t quote = i + 1;
        while (quote < n && s[quote] == '#') quote++;
        size_t hashes = quote - i - 1;
        if (quote < n && s[quote] == '"') {
            size_t pos = quote + 1;
            while (pos < n) {
                if (s[pos++] != '"') continue;
                size_t end = pos;
                while (end - pos < hashes && end < n && s[end] == '#') end++;
                if (end - pos == hashes) return end;
            }
            return n;
        }
    }
    return i + 1;
}

/* Walk source prose only, retaining original byte offsets for diagnostics.
   A TeX file is one span; a Lean file supplies its document comments. */
int document_text_next(const File *f, size_t n, size_t *cursor, size_t *start, size_t *end) {
    const char *s = f->data;
    if (!f->lean) {
        if (*cursor >= n) return 0;
        *start = *cursor;
        *end = *cursor = n;
        return 1;
    }
    for (size_t i = *cursor; i < n; i = lean_skip_non_doc(s, n, i)) {
        if (!lean_doc_at(s, n, i)) continue;
        size_t close = lean_doc_close(s, n, i);
        if (close == n) {
            die("unclosed Lean comment in %s", f->rel);
            return 0;
        }
        *start = i + 3;
        *end = close;
        const LeanCapture *capture = lean_capture_at(f, i);
        *cursor = capture ? capture->next : close + 2;
        return 1;
    }
    *cursor = n;
    return 0;
}

int include_at(const char *s, size_t n, size_t i, size_t *end, char **arg) {
    if (tex_is_escaped(s, i)) return 0;
    size_t k = 0;
    if (i + 6 <= n && !memcmp(s + i, "\\input", 6)) {
        k = 6;
    }
    if (i + 8 <= n && !memcmp(s + i, "\\include", 8)) {
        k = 8;
    }
    if (!k || (i + k < n && isalpha((unsigned char)s[i + k]))) {
        return 0;
    }
    size_t p = i + k;
    if (!arg_at(s, n, &p, arg)) {
        return 0;
    }
    *end = p;
    return 1;
}

int graphic_at(const char *s, size_t n, size_t i, size_t *end, char **arg) {
    if (tex_is_escaped(s, i)) return 0;
    if (i + 16 > n || memcmp(s + i, "\\includegraphics", 16)) {
        return 0;
    }
    size_t p = i + 16;
    if (p < n && isalpha((unsigned char)s[p])) {
        return 0;
    }
    while (p < n && isspace((unsigned char)s[p])) {
        p++;
    }
    if (p < n && s[p] == '[') {
        while (p < n && s[p] != ']') {
            p++;
        }
        if (p < n) {
            p++;
        }
    }
    if (!arg_at(s, n, &p, arg)) {
        return 0;
    }
    *end = p;
    return 1;
}
