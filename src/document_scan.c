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

/* Share citation recognition between @ref diagnostics and web prose. */
static int citation_kind(const char *name, size_t len) {
    static const struct {
        const char *name;
        int kind;
    } commands[] = {
        {"cite", CITE_MARKER}, {"citep", CITE_MARKER}, {"citenum", CITE_MARKER},
        {"citet", CITE_TEXT}, {"citealt", CITE_TEXT}, {"citealp", CITE_TEXT},
        {"citeauthor", CITE_AUTHOR}, {"citeyear", CITE_YEAR},
        {"citeyearpar", CITE_YEAR_PAREN}, {"citetitle", CITE_TITLE},
        {"parencite", CITE_MARKER}, {"autocite", CITE_MARKER}, {"textcite", CITE_TEXT},
        {"footcite", CITE_MARKER}, {"fullcite", CITE_MARKER}, {"supercite", CITE_MARKER}
    };
    if (len < 4 || (strncasecmp(name, "cite", 4) && strncasecmp(name + len - 4, "cite", 4)))
        return CITE_NONE;
    for (size_t i = 0; i < sizeof(commands) / sizeof(*commands); i++) {
        if (len == strlen(commands[i].name) && !strncasecmp(name, commands[i].name, len))
            return commands[i].kind;
    }
    return CITE_NONE;
}

/* A single optional note follows the citation. With two, the first precedes
   it. Notes borrow the source text, while the caller owns the key list. */
int tex_citation_at(const char *s, size_t n, size_t i, size_t *end, Citation *out) {
    if (i >= n || s[i] != '\\' || tex_is_escaped(s, i)) return 0;
    size_t p = i + 1;
    while (p < n && isalpha((unsigned char)s[p])) p++;
    Citation cite = {0};
    cite.kind = citation_kind(s + i + 1, p - i - 1);
    if (!cite.kind) return 0;
    if (p < n && s[p] == '*') p++;
    for (int j = 0; j < 2; j++) {
        while (p < n && isspace((unsigned char)s[p])) p++;
        if (p == n || s[p] != '[') break;
        size_t start = ++p, braces = 0;
        while (p < n && (braces || s[p] != ']')) {
            if (s[p] == '\\' && p + 1 < n) {
                p += 2;
                continue;
            }
            if (s[p] == '{') braces++;
            if (s[p] == '}' && braces) braces--;
            p++;
        }
        if (p == n) return 0;
        cite.before = cite.after;
        cite.before_len = cite.after_len;
        cite.after = s + start;
        cite.after_len = p - start;
        p++;
    }
    if (!arg_at(s, n, &p, &cite.keys)) return 0;
    if (!cite.keys[strspn(cite.keys, " \t\r\n,")]) {
        free(cite.keys);
        return 0;
    }
    *end = p;
    if (out) *out = cite;
    else free(cite.keys);
    return 1;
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

/* Share the built-in declaration vocabulary across document boxes, dependency
   discovery and syntax highlighting. The caller supplies one complete word. */
static int lean_word_is(const char *s, size_t n, const char *word) {
    return n && *s == *word && n == strlen(word) && !memcmp(s, word, n);
}

int lean_modifier(const char *s, size_t n) {
    static const char *const modifiers[] = {
        "private", "protected", "noncomputable", "partial", "unsafe", "local", "scoped"
    };
    for (size_t i = 0; i < sizeof(modifiers) / sizeof(*modifiers); i++) {
        if (lean_word_is(s, n, modifiers[i])) return 1;
    }
    return 0;
}

int lean_declaration_kind(const char *s, size_t n) {
    static const struct {
        const char *word;
        int kind;
    } declarations[] = {
        {"def", LEAN_DEF}, {"abbrev", LEAN_DEF}, {"opaque", LEAN_DEF},
        {"structure", LEAN_DEF}, {"class", LEAN_DEF}, {"inductive", LEAN_DEF},
        {"lemma", LEAN_LEMMA}, {"theorem", LEAN_THEOREM}, {"corollary", LEAN_COROLLARY},
        {"instance", LEAN_THEOREM}
    };
    for (size_t i = 0; i < sizeof(declarations) / sizeof(*declarations); i++) {
        if (lean_word_is(s, n, declarations[i].word)) return declarations[i].kind;
    }
    return LEAN_CODE;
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
