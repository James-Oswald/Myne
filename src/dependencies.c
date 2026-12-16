#include "myne_internal.h"


int keyword(const char *s, size_t n) {
    const char *kw[] = {"def",      "theorem", "lemma",     "instance", "by",       "import",
                        "namespace", "end",     "where",     "inductive", "structure", "example",
                        "variable", "open",    "simp",      "have",      "let",       "match",
                        "with",     "fun",     "if",        "then",      "else"};
    for (size_t i = 0; i < sizeof(kw) / sizeof(*kw); i++) {
        if (strlen(kw[i]) == n && !strncmp(s, kw[i], n)) {
            return 1;
        }
    }
    return 0;
}

static int dependency_name_char(unsigned char c) {
    return isalnum(c) || c == '_' || c == '\'' || c == '.' || c >= 0x80;
}

static int dependency_declaration(const char *s, size_t begin, size_t end, size_t *keyword,
                                  size_t *name, size_t *name_len, int *kind) {
    size_t p = begin;
    while (p < end && isspace((unsigned char)s[p])) {
        p++;
    }
    if (p != begin) {
        return 0;
    }
    for (;;) {
        if (p + 1 < end && s[p] == '@' && s[p + 1] == '[') {
            int depth = 1;
            p += 2;
            while (p < end && depth) {
                if (s[p] == '[') depth++;
                else if (s[p] == ']') depth--;
                p++;
            }
            while (p < end && isspace((unsigned char)s[p])) p++;
            continue;
        }
        size_t word = p;
        while (p < end && (isalpha((unsigned char)s[p]) || s[p] == '_')) p++;
        size_t word_len = p - word;
        const char *modifiers[] = {"private", "protected", "noncomputable", "partial", "unsafe",
                                   "local", "scoped"};
        int modifier = 0;
        for (size_t i = 0; i < sizeof(modifiers) / sizeof(*modifiers); i++) {
            if (word_len == strlen(modifiers[i]) && !memcmp(s + word, modifiers[i], word_len)) {
                modifier = 1;
                break;
            }
        }
        if (!modifier) {
            p = word;
            break;
        }
        while (p < end && isspace((unsigned char)s[p])) p++;
    }
    size_t cmd = p;
    while (p < end && (isalpha((unsigned char)s[p]) || s[p] == '_')) p++;
    size_t cmd_len = p - cmd;
    const char *definitions[] = {"def", "abbrev", "opaque", "structure", "class", "inductive"};
    int declaration_kind = LEAN_CODE;
    for (size_t i = 0; i < sizeof(definitions) / sizeof(*definitions); i++) {
        if (cmd_len == strlen(definitions[i]) && !memcmp(s + cmd, definitions[i], cmd_len)) {
            declaration_kind = LEAN_DEF;
            break;
        }
    }
    if ((cmd_len == 5 && !memcmp(s + cmd, "lemma", 5))) declaration_kind = LEAN_LEMMA;
    if ((cmd_len == 7 && !memcmp(s + cmd, "theorem", 7))) declaration_kind = LEAN_THEOREM;
    if ((cmd_len == 9 && !memcmp(s + cmd, "corollary", 9))) declaration_kind = LEAN_COROLLARY;
    if ((cmd_len == 8 && !memcmp(s + cmd, "instance", 8))) declaration_kind = LEAN_THEOREM;
    if (declaration_kind == LEAN_CODE || (p < end && !isspace((unsigned char)s[p]))) {
        return 0;
    }
    while (p < end && isspace((unsigned char)s[p])) p++;
    size_t id_start = p;
    if (p + 2 < end && (unsigned char)s[p] == 0xc2 && (unsigned char)s[p + 1] == 0xab) {
        p += 2;
        while (p + 1 < end && !((unsigned char)s[p] == 0xc2 && (unsigned char)s[p + 1] == 0xbb)) p++;
        if (p + 1 < end) p += 2;
    } else {
        while (p < end && dependency_name_char((unsigned char)s[p])) p++;
    }
    if (p == id_start) return 0;
    *keyword = cmd;
    *name = id_start;
    *name_len = p - id_start;
    *kind = declaration_kind;
    return 1;
}

/* Walk actual source lines, skipping examples inside comments and strings. */
static char *next_declaration(const char *source, size_t n, size_t *cursor,
                              size_t *start, size_t *keyword, int *kind) {
    while (*cursor < n) {
        size_t line = *cursor;
        while (line + 1 < n && source[line] == '/' && source[line + 1] == '-') {
            line = lean_skip_non_doc(source, n, line);
            while (line < n && (source[line] == ' ' || source[line] == '\t')) line++;
        }
        size_t end = line;
        while (end < n && source[end] != '\n') end = lean_skip_non_doc(source, n, end);
        *cursor = end < n ? end + 1 : end;
        size_t name, name_len;
        if (dependency_declaration(source, line, end, keyword, &name, &name_len, kind)) {
            *start = line;
            return slice(source + name, name_len);
        }
    }
    return NULL;
}

char *lean_next_name(const char *source, size_t n, size_t *cursor) {
    size_t start, keyword;
    int kind;
    return next_declaration(source, n, cursor, &start, &keyword, &kind);
}

static void dependency_collect_code(const char *source, int segment) {
    while (isspace((unsigned char)*source)) source++;
    size_t n = strlen(source), current_start = 0;
    int current_node = -1;
    int first = ndependency_nodes;
    size_t cursor = 0, line, keyword;
    int kind;
    char *name;
    while ((name = next_declaration(source, n, &cursor, &line, &keyword, &kind))) {
        if (current_node >= 0) {
            dependency_nodes[current_node].source = slice(source + current_start, line - current_start);
        }
        if (ndependency_nodes >= MAX_SEGS) {
            free(name);
            die("too many declarations for the dependency graph");
            return;
        }
        current_node = ndependency_nodes++;
        DependencyNode *node = &dependency_nodes[current_node];
        memset(node, 0, sizeof(*node));
        node->name = name;
        node->file = segs[segment].file;
        node->graph_id = current_node;
        node->doc_name = segs[segment].doc_name ? xstrdup(segs[segment].doc_name) : NULL;
        node->doc_nl = segs[segment].doc_nl ? xstrdup(segs[segment].doc_nl) : NULL;
        node->doc_formula = segs[segment].doc_formula ? xstrdup(segs[segment].doc_formula) : NULL;
        node->kind = current_node == first && segs[segment].declaration_kind != LEAN_CODE
                         ? segs[segment].declaration_kind : kind;
        node->segment = segment;
        node->page = -1;
        node->offset = keyword;
        current_start = line;
    }
    if (current_node >= 0) {
        dependency_nodes[current_node].source = slice(source + current_start, n - current_start);
        /* A doc comment names the following declaration. A capture title belongs
           to a single node only when the block has one named declaration, before
           pruning any unused definitions. */
        dependency_nodes[first].main_declaration = !segs[segment].capture || first == current_node;
    }
}

void dependency_collect(void) {
    for (int i = 0; i < nsegs; i++) {
        if (segs[i].kind == SEG_CODE) {
            dependency_collect_code(segs[i].s, i);
        }
    }
}

static int dependency_uses(const char *source, const char *name);

static LeanDependencyDecl *dependency_decl(const char *name, int file, int create) {
    for (int i = 0; i < nlean_dependency_decls; i++) {
        if (lean_dependency_decls[i].file == file &&
            !strcmp(lean_dependency_decls[i].name, name)) return &lean_dependency_decls[i];
    }
    if (!create) return NULL;
    if (nlean_dependency_decls == lean_dependency_cap) {
        lean_dependency_cap = lean_dependency_cap ? lean_dependency_cap * 2 : 128;
        lean_dependency_decls = realloc(lean_dependency_decls,
                                         (size_t)lean_dependency_cap * sizeof(*lean_dependency_decls));
        if (!lean_dependency_decls) exit(2);
    }
    LeanDependencyDecl *decl = &lean_dependency_decls[nlean_dependency_decls++];
    memset(decl, 0, sizeof(*decl));
    decl->name = xstrdup(name);
    decl->file = file;
    return decl;
}

void dependency_parse_lean_output(char *output_text, int file) {
    char *save = NULL;
    for (char *line = strtok_r(output_text, "\n", &save); line;
         line = strtok_r(NULL, "\n", &save)) {
        if (lean_hover_enabled && !strncmp(line, "MYNE_HOVER\t", 11)) {
            lean_hover_parse_line(line, file);
        } else if (elaborated_dependency_graph && !strncmp(line, "MYNE_DECL\t", 10)) {
            dependency_decl(line + 10, file, 1);
        } else if (elaborated_dependency_graph && !strncmp(line, "MYNE_EDGE\t", 10)) {
            char *from = line + 10, *sep = strchr(from, '\t');
            if (!sep || !sep[1]) continue;
            *sep++ = 0;
            LeanDependencyDecl *decl = dependency_decl(from, file, 1);
            if (decl->ndeps == decl->cap) {
                decl->cap = decl->cap ? decl->cap * 2 : 8;
                decl->deps = realloc(decl->deps, (size_t)decl->cap * sizeof(*decl->deps));
                if (!decl->deps) exit(2);
            }
            decl->deps[decl->ndeps++] = xstrdup(sep);
        }
    }
}

static int dependency_name_matches(const char *full, const char *name) {
    if (!strcmp(full, name)) return 1;
    size_t a = strlen(full), b = strlen(name);
    return a > b && full[a - b - 1] == '.' && !strcmp(full + a - b, name);
}

static int dependency_decl_index(const char *name, int preferred_file) {
    for (int i = 0; i < nlean_dependency_decls; i++) {
        if (lean_dependency_decls[i].file == preferred_file &&
            !strcmp(lean_dependency_decls[i].name, name)) return i;
    }
    for (int i = 0; i < nlean_dependency_decls; i++) {
        if (!strcmp(lean_dependency_decls[i].name, name)) return i;
    }
    return -1;
}

static void dependency_trace_elaborated(int root, int declaration, unsigned char *seen) {
    if (seen[declaration]) return;
    seen[declaration] = 1;
    LeanDependencyDecl *decl = &lean_dependency_decls[declaration];
    for (int i = 0; i < decl->ndeps; i++) {
        const char *used = decl->deps[i];
        int documented = -1;
        for (int j = 0; j < ndependency_nodes; j++) {
            if (dependency_nodes[j].resolved_name &&
                !strcmp(used, dependency_nodes[j].resolved_name)) {
                documented = j;
                break;
            }
        }
        if (documented >= 0) {
            if (documented != root)
                dependency_edge_cache[(size_t)root * dependency_edge_width + documented] = 1;
            continue;
        }
        int helper = dependency_decl_index(used, decl->file);
        if (helper >= 0) dependency_trace_elaborated(root, helper, seen);
    }
}

/* For edges touching an unresolved node, use the basic graph's text matcher.
 * A text reference can't distinguish two documented nodes with the same name. */
static void dependency_add_fallback_edges(void) {
    for (int to = 0; to < ndependency_nodes; to++) {
        const DependencyNode *target = &dependency_nodes[to];
        int unique = 1;
        for (int j = 0; j < ndependency_nodes; j++) {
            if (j != to && !strcmp(dependency_nodes[j].name, target->name)) {
                unique = 0;
                break;
            }
        }
        if (!unique) continue;
        for (int from = 0; from < ndependency_nodes; from++) {
            const DependencyNode *source = &dependency_nodes[from];
            if (from == to || (source->resolved_name && target->resolved_name)) continue;
            if (dependency_uses(source->source, target->name))
                dependency_edge_cache[(size_t)from * dependency_edge_width + to] = 1;
        }
    }
}

void dependency_elaborate(void) {
    if (failed) return;
    int with_deps = elaborated_dependency_graph && ndependency_nodes;
    unsigned char rendered[MAX_FILES] = {0};
    for (int i = 0; i < nsegs; i++) {
        if (segs[i].kind == SEG_CODE && segs[i].file >= 0) rendered[segs[i].file] = 1;
    }
    int queue[MAX_FILES], total = 0;
    for (int file = 0; file < nfiles; file++) {
        if (files[file].lean && (with_deps || rendered[file])) queue[total++] = file;
    }
    if (total) lean_analyze_files(queue, total, with_deps);
    if (failed) return;
    if (!with_deps) return;
    int matches[MAX_SEGS], needs_fallback = 0;
    for (int i = 0; i < ndependency_nodes; i++) {
        DependencyNode *node = &dependency_nodes[i];
        int match = -1, exact = -1;
        for (int j = 0; j < nlean_dependency_decls; j++) {
            LeanDependencyDecl *decl = &lean_dependency_decls[j];
            if (decl->file != node->file || !dependency_name_matches(decl->name, node->name))
                continue;
            if (!strcmp(decl->name, node->name)) exact = j;
            if (match >= 0 && exact < 0) match = -2;
            else if (match != -2) match = j;
        }
        if (exact >= 0) match = exact;
        matches[i] = match;
        if (match < 0) {
            fprintf(stderr, "myne: warning: cannot resolve elaborated declaration %s in %s (%s); "
                    "using text matching for its dependencies\n", node->name,
                    node->file >= 0 ? files[node->file].rel : "unknown file",
                    match == -2 ? "ambiguous name" : "no matching declaration");
            needs_fallback = 1;
            continue;
        }
        node->resolved_name = xstrdup(lean_dependency_decls[match].name);
    }
    dependency_edge_width = ndependency_nodes;
    dependency_edge_cache = calloc((size_t)ndependency_nodes * ndependency_nodes, 1);
    if (!dependency_edge_cache) exit(2);
    for (int i = 0; i < ndependency_nodes; i++) {
        if (matches[i] < 0) continue;
        unsigned char *seen = calloc((size_t)nlean_dependency_decls, 1);
        if (!seen) exit(2);
        dependency_trace_elaborated(i, matches[i], seen);
        free(seen);
    }
    if (needs_fallback) dependency_add_fallback_edges();
}

/* Both graph modes share the cached matrix, indexed by the original graph IDs.
 * Compaction changes array positions but not graph IDs. The storage is released
 * by clear_project, including on watch-mode rebuilds. */
int dependency_edge(int from, int to) {
    if (from == to) return 0;
    if (dependency_edge_cache)
        return dependency_edge_cache[(size_t)dependency_nodes[from].graph_id * dependency_edge_width +
                                dependency_nodes[to].graph_id];
    return dependency_uses(dependency_nodes[from].source, dependency_nodes[to].name);
}

static void dependency_cache_basic(void) {
    if (!ndependency_nodes || dependency_edge_cache || elaborated_dependency_graph) return;
    dependency_edge_width = ndependency_nodes;
    dependency_edge_cache = calloc((size_t)ndependency_nodes * ndependency_nodes, 1);
    if (!dependency_edge_cache) exit(2);
    for (int i = 0; i < ndependency_nodes; i++) {
        for (int j = 0; j < ndependency_nodes; j++) {
            if (i != j && dependency_uses(dependency_nodes[i].source, dependency_nodes[j].name)) {
                dependency_edge_cache[(size_t)i * dependency_edge_width + j] = 1;
            }
        }
    }
}

void dependency_prune(void) {
    if (!ndependency_nodes) return;
    dependency_cache_basic();

    /* Count each edge once. Removing a definition can make its dependencies
     * unreferenced; process just those definitions next rather than repeatedly
     * searching the source or rescanning the entire graph. Cycles and
     * theorem-like nodes are retained, exactly as in the old iterative prune. */
    int dependents[MAX_SEGS] = {0}, queue[MAX_SEGS];
    unsigned char removed[MAX_SEGS] = {0};
    for (int i = 0; i < ndependency_nodes; i++) {
        for (int j = 0; j < ndependency_nodes; j++) {
            if (dependency_edge(i, j)) dependents[j]++;
        }
    }
    int head = 0, tail = 0;
    for (int i = 0; i < ndependency_nodes; i++) {
        if (dependency_nodes[i].kind == LEAN_DEF && dependents[i] == 0)
            queue[tail++] = i;
    }
    while (head < tail) {
        int i = queue[head++];
        removed[i] = 1;
        for (int j = 0; j < ndependency_nodes; j++) {
            if (!dependency_edge(i, j)) continue;
            if (--dependents[j] == 0 && dependency_nodes[j].kind == LEAN_DEF)
                queue[tail++] = j;
        }
    }

    int kept = 0;
    for (int i = 0; i < ndependency_nodes; i++) {
        DependencyNode *node = &dependency_nodes[i];
        if (removed[i]) {
            free(node->name);
            free(node->source);
            free(node->slug);
            free(node->doc_name);
            free(node->doc_nl);
            free(node->doc_formula);
            free(node->resolved_name);
            memset(node, 0, sizeof(*node));
            continue;
        }
        if (kept != i) {
            dependency_nodes[kept] = *node;
            memset(node, 0, sizeof(*node));
        }
        kept++;
    }
    ndependency_nodes = kept;
}

/* Highlight Lean lexically; rendering does not invoke the Lean compiler. */

static int dependency_uses(const char *source, const char *name) {
    size_t len = strlen(name);
    if (!len) return 0;
    for (const char *p = source; (p = strstr(p, name)); p += len) {
        int left = p == source ||
                   !(isalnum((unsigned char)p[-1]) || p[-1] == '_' || p[-1] == '\'' ||
                     (unsigned char)p[-1] >= 0x80);
        int right = !p[len] ||
                    !(isalnum((unsigned char)p[len]) || p[len] == '_' || p[len] == '\'' ||
                      (unsigned char)p[len] >= 0x80);
        if (left && right) return 1;
    }
    return 0;
}

