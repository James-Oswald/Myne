#include "myne_internal.h"

static char config_path[PATH_MAX];

static int latex_error_line(const char *line) {
    return strstr(line, ": LaTeX Error:") ||
           (strstr(line, ": Package ") && strstr(line, " Error:")) ||
           strstr(line, ": Undefined control sequence") || strstr(line, ": Missing ") ||
           strstr(line, ": Emergency stop") || strstr(line, "Runaway argument") ||
           strstr(line, "Fatal error") || strstr(line, "I couldn't open") ||
           strstr(line, "could not be found") || strstr(line, "cannot run latexmk") ||
           strstr(line, "not found") || !strncmp(line, "! ", 2);
}

static int latex_source_error_line(const char *line) {
    const char *p = strstr(line, ".tex:");
    if (!p) return 0;
    p += 5;
    if (!isdigit((unsigned char)*p)) return 0;
    while (isdigit((unsigned char)*p)) p++;
    if (*p++ != ':') return 0;
    while (isspace((unsigned char)*p)) p++;
    return *p && !strstr(p, "Warning") && !strstr(p, "Overfull") &&
           !strstr(p, "Underfull") && !strstr(p, "Fatal error occurred");
}

static void report_latex_errors(const char *run_log) {
    FILE *in = fopen(run_log, "r");
    if (!in) {
        fprintf(stderr, "myne: could not read captured LaTeX output %s\n", run_log);
        return;
    }
    char line[4096];
    int shown = 0, context = 0;
    while (fgets(line, sizeof(line), in)) {
        if (strstr(line, "==> Fatal error occurred") && shown) continue;
        if (latex_error_line(line) || latex_source_error_line(line)) {
            if (!shown++) fputs("myne: LaTeX errors:\n", stderr);
            fprintf(stderr, "  %s", line);
            context = line[0] == '!' || latex_source_error_line(line) ? 4 : 0;
        } else if (context > 0) {
            fprintf(stderr, "  %s", line);
            context--;
            if (line[0] == 'l' && line[1] == '.') {
                context = 0;
            }
        }
    }
    fclose(in);
    if (!shown) {
        fprintf(stderr, "myne: no TeX error line found; compiler output was %s\n", run_log);
    }
}

/* Compile a watched TeX tree before publishing it to the local server. */
static void build_pdf(const char *tex) {
    char *pdf = document_pdf_name();
    char *source = xstrdup(pdf);
    strcpy(source + strlen(source) - 4, ".tex");
    char *run_log = join(tex, ".myne-latexmk.log");
    int exit_code = 1;
#ifdef _WIN32
    STARTUPINFOA startup = {0};
    PROCESS_INFORMATION process = {0};
    startup.cb = sizeof(startup);
    SECURITY_ATTRIBUTES security = {sizeof(security), NULL, TRUE};
    HANDLE output = CreateFileA(run_log, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                &security, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (output == INVALID_HANDLE_VALUE) {
        die("cannot capture LaTeX output in %s", run_log);
    }
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = output;
    startup.hStdError = output;
    size_t command_cap = strlen(source) + 140;
    char *command = xmalloc(command_cap);
    snprintf(command, command_cap,
             "latexmk -pdf -interaction=nonstopmode -halt-on-error -file-line-error \"%s\"", source);
    if (!failed && !CreateProcessA(NULL, command, NULL, NULL, TRUE, 0, NULL, tex, &startup, &process)) {
        die("cannot start latexmk for %s (Windows error %lu)", source,
            (unsigned long)GetLastError());
    } else if (!failed) {
        WaitForSingleObject(process.hProcess, INFINITE);
        DWORD code = 1;
        GetExitCodeProcess(process.hProcess, &code);
        exit_code = (int)code;
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    CloseHandle(output);
    free(command);
#else
    int output = open(run_log, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (output < 0) {
        die("cannot capture LaTeX output in %s: %s", run_log, strerror(errno));
    }
    pid_t child = failed ? -1 : fork();
    if (child == 0) {
        if (chdir(tex)) {
            perror("myne: cannot enter TeX output directory");
            _exit(127);
        }
        if (dup2(output, STDOUT_FILENO) < 0 || dup2(output, STDERR_FILENO) < 0) {
            perror("myne: cannot capture LaTeX output");
            _exit(127);
        }
        close(output);
        execlp("latexmk", "latexmk", "-pdf", "-interaction=nonstopmode",
               "-halt-on-error", "-file-line-error", source, (char *)NULL);
        perror("myne: cannot run latexmk");
        _exit(127);
    }
    close(output);
    if (child < 0 && !failed) {
        die("cannot start latexmk for %s: %s", source, strerror(errno));
    } else if (child > 0) {
        int status = 0;
        pid_t waited;
        do {
            waited = waitpid(child, &status, 0);
        } while (waited < 0 && errno == EINTR);
        if (waited == child && WIFEXITED(status)) {
            exit_code = WEXITSTATUS(status);
        }
    }
#endif
    if (!failed && exit_code) {
        die("PDF compilation failed for %s (latexmk exit status %d)", source, exit_code);
        report_latex_errors(run_log);
    }
    if (!failed) {
        const char *basename = strrchr(pdf, '/');
        basename = basename ? basename + 1 : pdf;
        char *compiled = join(tex, basename), *target = join(tex, pdf);
        if (strcmp(compiled, target) && copy_file(compiled, target)) {
            die("cannot install compiled PDF %s", target);
        } else if (!strcmp(compiled, target)) {
            struct stat st;
            if (stat(target, &st) || !S_ISREG(st.st_mode)) {
                die("latexmk did not create %s", target);
            }
        }
        free(compiled);
        free(target);
    }
    remove(run_log);
    free(run_log);
    free(source);
    free(pdf);
}

static int gather_root(const char *name, const char *kind, int for_tex) {
    char *path = name[0] == '/' ? xstrdup(name) : join(basedir, name);
    char *rel = project_rel(path);
    free(path);
    if (!rel) {
        die("%s is missing or outside the project: %s", kind, name);
        return -1;
    }
    if (!ends(rel, ".lean") && !ends(rel, ".tex")) {
        die("%s must name a .lean or .tex file: %s", kind, name);
        free(rel);
        return -1;
    }
    int index = gather(rel, for_tex);
    free(rel);
    return index;
}

/* Stage each build so parsing and writing errors leave the last successful output alone. */
static int build(int compile_pdf) {
    clear_project();
    free(doc_title);
    doc_title = NULL;
    free(doc_author);
    doc_author = NULL;
    int want_html = strcmp(format, "tex") != 0;
    int want_tex = strcmp(format, "html") != 0;
    int separate_tex = want_tex && tex_root && *tex_root;
    root_index = tex_root_index = -1;
    if (want_html || !separate_tex) {
        root_index = gather_root(root, "root file", want_tex && !separate_tex);
        if (failed || root_index < 0) {
            return -1;
        }
    }
    int html_file_count = nfiles;
    if (separate_tex) {
        if (!ends(tex_root, ".tex")) {
            die("texRoot must name a .tex file: %s", tex_root);
            return -1;
        }
        tex_root_index = gather_root(tex_root, "TeX root", 1);
        if (failed || tex_root_index < 0) {
            return -1;
        }
    } else if (want_tex) {
        tex_root_index = root_index;
    }
    if (root_index < 0) {
        root_index = tex_root_index;
    }
    translate_parallel();
    flatten(root_index, 0);
    if (appendix_capture) {
        die("missing --myne:appendix_end");
    }
    for (int i = 0; i < nappendix_segs && !failed; i++) {
        if (nsegs >= MAX_SEGS) {
            die("document has too many segments");
            break;
        }
        segs[nsegs++] = appendix_segs[i];
        appendix_segs[i].s = NULL;
        appendix_segs[i].doc_name = NULL;
        appendix_segs[i].doc_nl = NULL;
        appendix_segs[i].doc_formula = NULL;
        appendix_segs[i].capture_body = NULL;
        appendix_segs[i].label = NULL;
    }
    if (failed) {
        return -1;
    }
    if (strcmp(format, "tex")) {
        load_bibliographies(html_file_count);
        if (failed) {
            return -1;
        }
        dependency_collect();
        if (lean_hover_enabled || (elaborated_dependency_graph && ndependency_nodes))
            dependency_elaborate();
        if (failed) return -1;
        dependency_prune();
        if (render_html_document()) return -1;
    }
    if (mkdirs(output)) {
        die("cannot create output directory %s", output);
        return -1;
    }
    char *stage = join(output, ".myne-stage");
    remove_tree(stage);
    mkdirs(stage);
    char *html = join(stage, "html"), *tex = join(stage, "tex");
    if (strcmp(format, "tex")) {
        write_html(html);
        if (!failed) {
            project_assets("", html, NULL, 0);
        }
        if (!failed) {
            char *final = join(output, "html");
            remove_tree(final);
            if (rename(html, final)) {
                die("cannot install HTML output");
            } else {
                pthread_mutex_lock(&epoch_lock);
                epoch++;
                pthread_mutex_unlock(&epoch_lock);
            }
            free(final);
        }
    }
    if (!failed && strcmp(format, "html")) {
        write_tex(tex);
        if (!failed) {
            project_assets("", NULL, tex, 0);
        }
    }
    if (!failed && compile_pdf) {
        build_pdf(tex);
    } else if (!failed && !strcmp(format, "both")) {
        char *pdf = document_pdf_name();
        char *old_tex = join(output, "tex"), *old_pdf = join(old_tex, pdf);
        char *new_pdf = join(tex, pdf);
        struct stat st;
        if (!stat(old_pdf, &st) && S_ISREG(st.st_mode) && copy_file(old_pdf, new_pdf)) {
            die("cannot preserve generated PDF %s", old_pdf);
        }
        free(pdf);
        free(old_tex);
        free(old_pdf);
        free(new_pdf);
    }
    if (!failed) {
        if (strcmp(format, "html")) {
            char *final = join(output, "tex");
            remove_tree(final);
            if (rename(tex, final)) {
                die("cannot install TeX output");
            }
            free(final);
        }
    }
    remove_tree(stage);
    free(stage);
    free(html);
    free(tex);
    if (!failed) {
        if (!strcmp(format, "tex")) {
            pthread_mutex_lock(&epoch_lock);
            epoch++;
            pthread_mutex_unlock(&epoch_lock);
        }
        fprintf(stderr, "myne: built %d files, %d pages in %s\n", nfiles, npages, output);
    }
    return failed ? -1 : 0;
}

typedef struct {
    char key;
    const char *name, *value, *help;
} Option;

static const Option options[] = {
    {'i', NULL, "PATH", "Use a project directory or a Lean or TeX root file."},
    {'c', "--config", "FILE", "Read this manifest instead of myne.toml."},
    {'f', NULL, "FORMAT", "Generate html, tex or both."},
    {'o', NULL, "DIR", "Set the output directory."},
    {'s', NULL, "STYLE", "Use plain, verso, hutter or a CSS file."},
    {'C', "--collapsible-sidebar", NULL, "Enable a collapsible table of contents in HTML."},
    {'b', "--hide-proofs", NULL, "Show Lean statements with proofs folded to by ... in HTML."},
    {'P', "--pdf", NULL, "Compile the PDF with latexmk (tex or both)."},
    {'w', "--watch", NULL, "Rebuild when project files change."},
    {'S', "--serve", NULL, "Watch and serve a live preview (html or both)."},
    {'p', "--port", "N", "Prefer this preview port (default 8000)."},
    {'H', "--lean-hover", NULL, "Show Lean hovers and tactic goals in HTML."},
    {'r', "--hover-depth", "N", "Set hover levels (default 1, 0 off, -1 fully recursive)."},
    {'d', "--elaborated-deps", NULL, "Use Lean to compute dependency edges."},
    {'a', "--lean-analysis", NULL, "Same as -a1. Choose a level with -aN or --lean-analysis=N."},
    {'A', "--full-analysis", NULL, "Same as -a3."},
    {'j', "--lean-workers", "N", "Use 1 or 2 Lean workers (default 2)."},
    {'n', "--no-cache", NULL, "Skip Lean analysis cache reads and writes."},
    {'F', "--fresh-lean-workers", NULL, "Restart Lean after each analyzed file (one-shot, one worker)."},
    {'h', "--help", NULL, "Print this help and exit."},
};

static const Option *find_option(const char *arg) {
    for (size_t i = 0; i < sizeof(options) / sizeof(*options); i++) {
        const Option *opt = &options[i];
        if ((arg[0] == '-' && arg[1] == opt->key && !arg[2]) ||
            (opt->name && !strcmp(arg, opt->name))) {
            return opt;
        }
    }
    return NULL;
}

static void usage(void) {
    puts("Usage: myne [options]\n");
    for (size_t i = 0; i < sizeof(options) / sizeof(*options); i++) {
        const Option *opt = &options[i];
        char label[64];
        snprintf(label, sizeof(label), "-%c%s%s%s%s", opt->key, opt->name ? ", " : "",
                 opt->name ? opt->name : "", opt->value ? " " : "", opt->value ? opt->value : "");
        printf("  %-27s%s\n", label, opt->help);
    }
    puts("\nLean analysis levels (HTML)\n"
         "  -a0  Read source text only (default).\n"
         "  -a1  Use Lean for dependencies, proof states and one level of hovers.\n"
         "  -a2  Add recursive hovers in the main text.\n"
         "  -a3  Include appendices and experimental LaTeX formula hovers too.");
}

int main(int argc, char **argv) {
    /* Help takes precedence even if another option is incomplete. */
    for (int i = 1; i < argc; i++) {
        const Option *opt = find_option(argv[i]);
        if (opt && opt->key == 'h') {
            usage();
            return 0;
        }
    }
    int watch = 0, serve = 0, explicit_config = 0, pdf = 0;
    int collapsible_sidebar = 0, hide_proofs = 0;
    int level = -1, hover = 0, deps = 0;
    int depth_given = 0, hover_depth = 1;
    char *input_arg = ".", *format_arg = NULL, *output_arg = NULL, *style_arg = NULL;
    format = xstrdup("html");
    style = xstrdup("plain");
    page_heading = xstrdup("section");
    snprintf(output, sizeof(output), "out");
    snprintf(config_path, sizeof(config_path), "myne.toml");
    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i], *level_arg = NULL;
        if (!strncmp(arg, "-a", 2) && arg[2]) level_arg = arg + 2;
        else if (!strncmp(arg, "--lean-analysis=", strlen("--lean-analysis=")))
            level_arg = arg + strlen("--lean-analysis=");
        const Option *opt = find_option(level_arg ? "-a" : arg);
        if (!opt || (opt->value && i + 1 == argc)) {
            usage();
            die("unknown or incomplete option %s", argv[i]);
            return 1;
        }
        char *value = opt->value ? argv[++i] : NULL;
        switch (opt->key) {
        case 'c':
            snprintf(config_path, sizeof(config_path), "%s", value);
            explicit_config = 1;
            break;
        case 'i': input_arg = value; break;
        case 'f': format_arg = value; break;
        case 'o': output_arg = value; break;
        case 's': style_arg = value; break;
        case 'C': collapsible_sidebar = 1; break;
        case 'b': hide_proofs = 1; break;
        case 'P': pdf = 1; break;
        case 'w': watch = 1; break;
        case 'S': serve = watch = live = 1; break;
        case 'H': hover = 1; break;
        case 'r': {
            char *end;
            errno = 0;
            long depth = strtol(value, &end, 10);
            if (errno || end == value || *end || depth < -1 || depth > INT_MAX) {
                die("--hover-depth must be -1 or a nonnegative integer");
                return 1;
            }
            hover_depth = (int)depth;
            depth_given = 1;
            break;
        }
        case 'd': deps = 1; break;
        case 'a':
            if (!level_arg && i + 1 < argc && argv[i + 1][0] != '-') level_arg = argv[++i];
            level = level_arg ? parse_analysis_level(level_arg, opt->name) : 1;
            if (failed) return 1;
            break;
        case 'A': level = 3; break;
        case 'n': lean_cache_enabled = 0; break;
        case 'F': lean_fresh_workers = 1; break;
        case 'p': {
            char *end;
            errno = 0;
            long parsed = strtol(value, &end, 10);
            if (errno || end == value || *end || parsed < 1 || parsed > 65535) {
                die("invalid port %s", value);
                return 1;
            }
            port = (int)parsed;
            break;
        }
        case 'j':
            if (strcmp(value, "1") && strcmp(value, "2")) {
                die("--lean-workers must be 1 or 2");
                return 1;
            }
            lean_workers = value[0] - '0';
            break;
        }
    }
#ifdef _WIN32
    normalize_path(config_path);
    normalize_path(input_arg);
#endif
    struct stat st;
    int input_is_dir = !stat(input_arg, &st) && S_ISDIR(st.st_mode);
    if (input_is_dir && !explicit_config) {
        char *manifest = join(input_arg, "myne.toml");
        snprintf(config_path, sizeof(config_path), "%s", manifest);
        free(manifest);
        explicit_config = 1;
    }
    char *config_abs = NULL;
    if (access(config_path, R_OK) == 0) {
        char resolved[PATH_MAX];
        if (realpath(config_path, resolved)) {
            config_abs = xstrdup(resolved);
        }
    }
    if (explicit_config && !config_abs) {
        die("cannot read config %s", config_path);
        return 1;
    }
    if (config_abs) {
        char *slash = strrchr(config_abs, '/');
        *slash = 0;
        snprintf(basedir, sizeof(basedir), "%s", config_abs);
        *slash = '/';
        load_config(config_abs);
        if (failed) {
            return 1;
        }
    } else if (!getcwd(basedir, sizeof(basedir))) {
        perror("getcwd");
        return 1;
    }
#ifdef _WIN32
    normalize_path(basedir);
#endif
    /* Apply command-line overrides after loading the selected manifest. */
    if (!input_is_dir) root = input_arg;
    if (format_arg) format = format_arg;
    if (style_arg) style = style_arg;
    if (collapsible_sidebar) web_collapsible_sidebar = 1;
    if (hide_proofs) web_hide_proofs = 1;
    int preset = level >= 0 ? level : web_analysis_level;
    if (preset >= 0) {
        lean_hover_enabled = elaborated_dependency_graph = preset > 0;
        lean_hover_depth = preset >= 2 ? -1 : 1;
        if (preset == 3) appendix_hover_enabled = formula_hover_enabled = 1;
    }
    /* An explicit -a0 guarantees a source-only preview, even with other flags. */
    if (level != 0) {
        if (depth_given) lean_hover_depth = hover_depth;
        if (hover || depth_given) lean_hover_enabled = lean_hover_depth != 0;
        if (deps) elaborated_dependency_graph = 1;
    }
    if (output_arg) {
        snprintf(output, sizeof(output), "%s", output_arg);
#ifdef _WIN32
        normalize_path(output);
#endif
    }
    if (!root || (strcmp(format, "html") && strcmp(format, "tex") && strcmp(format, "both"))) {
        usage();
        die("root or format is invalid");
        return 1;
    }
    if (pdf && !strcmp(format, "html")) {
        die("--pdf requires tex or both format");
        return 1;
    }
    if (serve && !strcmp(format, "tex")) {
        die("--serve requires html or both format");
        return 1;
    }
    if (port < 1 || port > 65535) {
        die("invalid port");
        return 1;
    }
    if (strcmp(style, "plain") && strcmp(style, "verso") && strcmp(style, "hutter") &&
        !ends(style, ".css")) {
        die("unknown style %s", style);
        return 1;
    }
    page_heading_level = structural(page_heading);
    if (page_heading_level < 2 || page_heading_level > 6) {
        die("pageHeading must be part, chapter, section, subsection, or subsubsection");
        return 1;
    }
    if (output[0] != '/') {
        char *absolute = join(basedir, output);
        snprintf(output, sizeof(output), "%s", absolute);
        free(absolute);
    }
    char resolved_output[PATH_MAX];
    struct stat output_stat;
    if (mkdirs(output) || !realpath(output, resolved_output) ||
        stat(resolved_output, &output_stat) || !S_ISDIR(output_stat.st_mode)) {
        die("cannot create output directory %s", output);
        return 1;
    }
    if (!strcmp(resolved_output, basedir)) {
        die("outputDir must be a separate directory from the project root");
        return 1;
    }
    snprintf(output, sizeof(output), "%s", resolved_output);
    if (lean_fresh_workers && (watch || lean_workers != 1)) {
        die("--fresh-lean-workers requires a one-shot build with -j 1");
        return 1;
    }
    lean_incremental = watch && lean_cache_enabled;
    unsigned long long previous = watch ? project_fingerprint() ^ lean_watch_environment(0) : 0;
    int compile_pdf = pdf || (watch && !strcmp(format, "both"));
    if (build(compile_pdf)) {
        if (!watch) {
            fprintf(stderr, "myne: build failed; successful output formats were refreshed. Fix the errors above and rerun.\n");
            return 1;
        }
        fprintf(stderr,
                "myne: initial build failed; successful output formats were refreshed, if available. "
                "Fix the errors above; the watcher will retry after a project file changes.\n");
    }
    if (serve && start_server()) {
        return 1;
    }
    if (!watch) {
        return 0;
    }
    int fallback = failed || !lean_cache_enabled;
    unsigned long long local = fallback ? lean_watch_environment(1) : 0;
    struct timespec delay = {0, 500000000};
    for (;;) {
        nanosleep(&delay, NULL);
        unsigned long long next = project_fingerprint() ^ lean_watch_environment(0);
        unsigned long long next_local = fallback ? lean_watch_environment(1) : 0;
        if (lean_watch_inputs_changed() || next != previous || next_local != local) {
            previous = next;
            if (build(compile_pdf)) {
                fprintf(stderr,
                        "myne: rebuild failed; successful output formats were refreshed. Fix the errors above; "
                        "Myne will retry after another project file change.\n");
            }
            fallback = failed || !lean_cache_enabled;
            local = fallback ? lean_watch_environment(1) : 0;
        }
    }
}
