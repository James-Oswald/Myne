#include "myne_internal.h"
#include "lean_hover.inc"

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

char *lean_syntactic_name(const char *source, size_t n) {
    for (size_t line = 0; line < n;) {
        size_t end = line;
        while (end < n && source[end] != '\n') end++;
        size_t keyword = 0, name = 0, name_len = 0;
        int kind = LEAN_CODE;
        if (dependency_declaration(source, line, end, &keyword, &name, &name_len, &kind)) {
            return slice(source + name, name_len);
        }
        line = end < n ? end + 1 : end;
    }
    return NULL;
}

static void dependency_collect_code(const char *source, int segment) {
    while (isspace((unsigned char)*source)) source++;
    size_t n = strlen(source), current_start = 0;
    int current_node = -1;
    int first_declaration = 1;
    for (size_t line = 0; line < n;) {
        size_t end = line;
        while (end < n && source[end] != '\n') end++;
        size_t keyword = 0, name = 0, name_len = 0;
        int kind = LEAN_CODE;
        if (dependency_declaration(source, line, end, &keyword, &name, &name_len, &kind)) {
            if (current_node >= 0) {
                dependency_nodes[current_node].source = slice(source + current_start, line - current_start);
            }
            if (ndependency_nodes >= MAX_SEGS) {
                die("too many declarations for the dependency graph");
                return;
            }
            current_node = ndependency_nodes++;
            DependencyNode *node = &dependency_nodes[current_node];
            memset(node, 0, sizeof(*node));
            node->name = slice(source + name, name_len);
            node->file = segs[segment].file;
            node->graph_id = current_node;
            node->doc_name = segs[segment].doc_name ? xstrdup(segs[segment].doc_name) : NULL;
            node->doc_nl = segs[segment].doc_nl ? xstrdup(segs[segment].doc_nl) : NULL;
            node->doc_formula = segs[segment].doc_formula ? xstrdup(segs[segment].doc_formula) : NULL;
            node->kind = first_declaration && segs[segment].declaration_kind != LEAN_CODE
                             ? segs[segment].declaration_kind : kind;
            first_declaration = 0;
            node->segment = segment;
            node->page = -1;
            node->offset = keyword;
            current_start = line;
        }
        line = end < n ? end + 1 : end;
    }
    if (current_node >= 0) {
        dependency_nodes[current_node].source = slice(source + current_start, n - current_start);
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

static void dependency_parse_lean_output(char *output_text, int file) {
    char *save = NULL;
    for (char *line = strtok_r(output_text, "\n", &save); line;
         line = strtok_r(NULL, "\n", &save)) {
        if (lean_hover_enabled && !strncmp(line, "MYNE_HOVER\t", 11)) {
            lean_hover_parse_line(line, file);
        } else if (!strncmp(line, "MYNE_DECL\t", 10)) {
            dependency_decl(line + 10, file, 1);
        } else if (!strncmp(line, "MYNE_EDGE\t", 10)) {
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

static size_t dependency_skip_header_space(const char *s, size_t p) {
    for (;;) {
        while (isspace((unsigned char)s[p])) p++;
        if (s[p] == '-' && s[p + 1] == '-') {
            while (s[p] && s[p] != '\n') p++;
        } else if (s[p] == '/' && s[p + 1] == '-') {
            int depth = 1;
            p += 2;
            while (s[p] && depth) {
                if (s[p] == '/' && s[p + 1] == '-') { depth++; p += 2; }
                else if (s[p] == '-' && s[p + 1] == '/') { depth--; p += 2; }
                else p++;
            }
        } else {
            return p;
        }
    }
}

static size_t dependency_import_position(const char *s, int *is_module) {
    size_t p = dependency_skip_header_space(s, 0);
    int module = !strncmp(s + p, "module", 6) &&
                 (s[p + 6] == '\n' || s[p + 6] == '\r' || !s[p + 6]);
    *is_module = module;
    if (module) {
        while (s[p] && s[p] != '\n') p++;
        if (s[p]) p++;
        p = dependency_skip_header_space(s, p);
    }
    if (!strncmp(s + p, "prelude", 7) &&
        (s[p + 7] == '\n' || s[p + 7] == '\r' || !s[p + 7])) {
        while (s[p] && s[p] != '\n') p++;
        if (s[p]) p++;
        return p;
    }
    return module ? p : 0;
}

/* A Myne manifest may live below the Lake project root (for example in src/). */
static char *dependency_lake_root(void) {
    char *dir = xstrdup(basedir);
    for (;;) {
        char *leanfile = join(dir, "lakefile.lean");
        char *tomlfile = join(dir, "lakefile.toml");
        int found = access(leanfile, F_OK) == 0 || access(tomlfile, F_OK) == 0;
        free(leanfile);
        free(tomlfile);
        if (found) return dir;
        char *slash = strrchr(dir, '/');
        if (!slash || slash == dir) break;
        *slash = 0;
    }
    free(dir);
    return NULL;
}

/* Elaborate each source once, with InfoTree export when hover is enabled. */
static void dependency_elaborate_file(int file, int with_deps) {
#ifdef _WIN32
    char temporary[PATH_MAX];
    char temp_file[PATH_MAX];
    DWORD temp_len = GetTempPathA((DWORD)sizeof(temporary), temporary);
    if (!temp_len || temp_len >= sizeof(temporary) ||
        !GetTempFileNameA(temporary, "myn", 0, temp_file) || !DeleteFileA(temp_file)) {
        die("cannot create temporary Lean directory");
        return;
    }
    snprintf(temporary, sizeof(temporary), "%s", temp_file);
    if (!CreateDirectoryA(temporary, NULL)) {
        die("cannot create temporary Lean directory");
        return;
    }
    normalize_path(temporary);
#else
    char temporary[] = "/tmp/myne-lean-XXXXXX";
    if (!mkdtemp(temporary)) {
        die("cannot create temporary Lean directory: %s", strerror(errno));
        return;
    }
#endif
    char *source_path = join(temporary, "source.lean");
    char *result_path = join(temporary, "result.txt");
    char *lake_root = dependency_lake_root();
    char *helper = NULL, *records = NULL, *original = NULL;
    const char *dep_mode = with_deps ? "deps" : "hover";
    Buf source = {0};
    if (lean_hover_enabled) {
        helper = join(temporary, "myne_hover.lean");
        records = join(temporary, "hover.txt");
        original = join(basedir, files[file].rel);
        add(&source, files[file].data);
        if (write_all(helper, lean_hover_source, sizeof(lean_hover_source) - 1)) {
            die("cannot write temporary Lean hover helper");
            goto cleanup;
        }
    } else {
        int is_module = 0;
        size_t import_at = dependency_import_position(files[file].data, &is_module);
        addn(&source, files[file].data, import_at);
        add(&source, is_module ? "public import Lean\n" : "import Lean\n");
        add(&source, files[file].data + import_at);
        add(&source, "\n\nopen Lean Elab Command\n"
                     "elab \"#myne_dependencies\" : command => do\n"
                     "  let env ← getEnv\n"
                     "  for (name, ci) in env.constants do\n"
                     "    if !env.isImportedConst name then\n"
                     "      IO.println s!\"MYNE_DECL\\t{name}\"\n"
                     "      for dep in ci.getUsedConstantsAsSet do\n"
                     "        IO.println s!\"MYNE_EDGE\\t{name}\\t{dep}\"\n"
                     "#myne_dependencies\n");
    }
    if (write_all(source_path, source.s, source.n)) {
        die("cannot write temporary Lean source for %s", files[file].rel);
        goto cleanup;
    }
#ifdef _WIN32
    SECURITY_ATTRIBUTES output_security = {sizeof(SECURITY_ATTRIBUTES), NULL, TRUE};
    HANDLE output_handle = CreateFileA(result_path, GENERIC_WRITE, FILE_SHARE_READ,
                                       &output_security,
                                       CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (output_handle == INVALID_HANDLE_VALUE) {
        die("cannot create Lean output for %s", files[file].rel);
        goto cleanup;
    }
    STARTUPINFOA startup = {0};
    PROCESS_INFORMATION process = {0};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = output_handle;
    startup.hStdError = output_handle;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    const char *program = lake_root ? "lake env lean" : "lean";
    size_t command_cap = strlen(program) + strlen(source_path) * 2 + 32;
    if (helper) command_cap += strlen(helper) + strlen(original) + strlen(records) + 32;
    char *command = xmalloc(command_cap);
    if (helper) {
        snprintf(command, command_cap, "%s --run \"%s\" \"%s\" \"%s\" \"%s\" %s",
                 program, helper, source_path, original, records, dep_mode);
    } else {
        snprintf(command, command_cap, "%s \"%s\"", program, source_path);
    }
    BOOL created = CreateProcessA(NULL, command, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                                  NULL, lake_root ? lake_root : basedir, &startup, &process);
    CloseHandle(output_handle);
    free(command);
    if (!created) {
        die("cannot start Lean for %s (Windows error %lu)", files[file].rel,
            (unsigned long)GetLastError());
        goto cleanup;
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    char *result = read_all(result_path);
    if (exit_code != 0 || !result) {
        die("Lean elaboration failed for %s:\n%.6000s", files[file].rel,
            result ? result : "Lean produced no output");
    }
    free(result);
#else
    int out_fd = open(result_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (out_fd < 0) {
        die("cannot create Lean output for %s", files[file].rel);
        goto cleanup;
    }
    pid_t child = fork();
    if (child == 0) {
        if (chdir(lake_root ? lake_root : basedir)) {
            perror("myne: cannot enter Lean project");
            _exit(127);
        }
        dup2(out_fd, STDOUT_FILENO);
        dup2(out_fd, STDERR_FILENO);
        close(out_fd);
        if (helper && lake_root) {
            execlp("lake", "lake", "env", "lean", "--run", helper,
                   source_path, original, records, dep_mode, (char *)NULL);
        } else if (helper) {
            execlp("lean", "lean", "--run", helper,
                   source_path, original, records, dep_mode, (char *)NULL);
        } else if (lake_root) {
            execlp("lake", "lake", "env", "lean", source_path, (char *)NULL);
        } else {
            execlp("lean", "lean", source_path, (char *)NULL);
        }
        perror("myne: cannot run Lean or Lake");
        _exit(127);
    }
    close(out_fd);
    if (child < 0) {
        die("cannot start Lean for %s: %s", files[file].rel, strerror(errno));
        goto cleanup;
    }
    int status = 0;
    pid_t waited;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited < 0 && errno == EINTR);
    char *result = read_all(result_path);
    if (waited != child || !WIFEXITED(status) || WEXITSTATUS(status) != 0 || !result) {
        die("Lean elaboration failed for %s:\n%.6000s", files[file].rel,
            result ? result : "Lean produced no output");
    }
    free(result);
#endif
    if (!failed) {
        char *data = read_all(records ? records : result_path);
        if (!data) {
            die("cannot read Lean elaboration records for %s", files[file].rel);
        } else {
            dependency_parse_lean_output(data, file);
            if (helper) lean_hover_sort(file);
            free(data);
        }
    }
cleanup:
    if (helper) unlink(helper);
    if (records) unlink(records);
    free(helper);
    free(records);
    free(original);
    free(source.s);
    free(lake_root);
    unlink(source_path);
    unlink(result_path);
#ifdef _WIN32
    RemoveDirectoryA(temporary);
#else
    rmdir(temporary);
#endif
    free(source_path);
    free(result_path);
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

static double analysis_time(void) {
#ifdef _WIN32
    return GetTickCount64() / 1000.0;
#else
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) return -1;
    return now.tv_sec + now.tv_nsec / 1e9;
#endif
}

static int can_redraw_progress(void) {
#ifdef _WIN32
    DWORD mode;
    return GetConsoleMode(GetStdHandle(STD_ERROR_HANDLE), &mode) &&
           (mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#else
    const char *term = getenv("TERM");
    return isatty(fileno(stderr)) && term && strcmp(term, "dumb");
#endif
}

static void analysis_progress(int done, int total, const char *next, double start, int redraw) {
    /* End each update with a newline so Lean errors appear on their own line. */
    if (redraw && done) fputs("\033[F\033[2K", stderr);
    int filled = 16 * done / total;
    fprintf(stderr, "myne: Lean analysis [%.*s%.*s] %d/%d files (%d%%)",
            filled, "################", 16 - filled, "................",
            done, total, 100 * done / total);
    if (next) {
        if (done && start >= 0) {
            double elapsed = analysis_time() - start;
            if (elapsed >= 0) {
                double remaining = elapsed * (total - done) / done;
                fprintf(stderr, ", ~%.0fs left", remaining < 1 ? 1.0 : remaining);
            }
        }
        fprintf(stderr, ": %s", next);
    }
    fputc('\n', stderr);
    fflush(stderr);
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
    double start = analysis_time();
    int redraw = can_redraw_progress();
    for (int done = 0; done < total; done++) {
        int file = queue[done];
        analysis_progress(done, total, files[file].rel, start, redraw);
        dependency_elaborate_file(file, with_deps);
        if (failed) return;
    }
    if (total) analysis_progress(total, total, NULL, start, redraw);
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

