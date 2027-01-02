#include "myne_internal.h"
#include "lean_hover.inc"
#include <stdint.h>

typedef unsigned long long Hash;
#define HASH_INIT 14695981039346656037ULL
static Hash mix(Hash h, const void *bytes, size_t n) {
    const unsigned char *p = bytes;
    while (n--) h = (h ^ *p++) * 1099511628211ULL;
    return h;
}
static Hash mix_string(Hash h, const char *s) {
    return mix(h, s, strlen(s) + 1);
}

typedef struct {
    char *dir, *inputs;
    Hash input_signature;
    FILE *requests, *replies;
    Hash environment;
#ifdef _WIN32
    HANDLE process;
#else
    pid_t pid;
#endif
} LeanWorker;

static LeanWorker primary, extra;

static void stop_worker(LeanWorker *w) {
    if (w->requests) fclose(w->requests); /* EOF tells Lean to exit. */
    if (w->replies) fclose(w->replies);
#ifdef _WIN32
    if (w->process) {
        WaitForSingleObject(w->process, INFINITE);
        CloseHandle(w->process);
    }
#else
    if (w->pid > 0) {
        while (waitpid(w->pid, NULL, 0) < 0 && errno == EINTR) {}
    }
#endif
    if (w->dir) remove_tree(w->dir);
    free(w->inputs);
    free(w->dir);
    memset(w, 0, sizeof(*w));
}

/* The helper reserves stdout for progress and acknowledgments; Lean diagnostics go to stderr. */
static int spawn_worker(LeanWorker *w, const char *lake, const char *helper) {
    char depth[16];
    snprintf(depth, sizeof(depth), "%d", lean_hover_depth);
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
    HANDLE in = NULL, send = NULL, receive = NULL, out = NULL;
    int ok = 0;
    if (!CreatePipe(&in, &send, &sa, 0) || !CreatePipe(&receive, &out, &sa, 0) ||
        !SetHandleInformation(send, HANDLE_FLAG_INHERIT, 0) ||
        !SetHandleInformation(receive, HANDLE_FLAG_INHERIT, 0)) goto finish;
    STARTUPINFOA startup = {0};
    PROCESS_INFORMATION pi = {0};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = in;
    startup.hStdOutput = out;
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    size_t cap = strlen(helper) + strlen(w->dir) + strlen(depth) + 48;
    char *cmd = xmalloc(cap);
    snprintf(cmd, cap, "%s --run \"%s\" \"%s\" %s", lake ? "lake env lean" : "lean",
             helper, w->dir, depth);
    BOOL created = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW,
                                  NULL, lake ? lake : basedir, &startup, &pi);
    free(cmd);
    if (!created) goto finish;
    w->process = pi.hProcess;
    CloseHandle(pi.hThread);
    int fd = _open_osfhandle((intptr_t)send, _O_BINARY | _O_WRONLY);
    if (fd < 0) goto finish;
    send = NULL;
    if (!(w->requests = _fdopen(fd, "wb"))) { _close(fd); goto finish; }
    int r = _open_osfhandle((intptr_t)receive, _O_BINARY | _O_RDONLY);
    if (r < 0) goto finish;
    receive = NULL;
    if (!(w->replies = _fdopen(r, "rb"))) { _close(r); goto finish; }
    ok = 1;
finish:
    if (in) CloseHandle(in);
    if (send) CloseHandle(send);
    if (receive) CloseHandle(receive);
    if (out) CloseHandle(out);
    return ok;
#else
    int in[2], out[2];
    if (pipe(in)) return 0;
    if (pipe(out)) { close(in[0]); close(in[1]); return 0; }
    w->pid = fork();
    if (w->pid == 0) {
        if (dup2(in[0], STDIN_FILENO) < 0 || dup2(out[1], STDOUT_FILENO) < 0) _exit(127);
        close(in[0]); close(in[1]); close(out[0]); close(out[1]);
        if (chdir(lake ? lake : basedir)) _exit(127);
        if (lake) execlp("lake", "lake", "env", "lean", "--run", helper, w->dir, depth, (char *)NULL);
        else execlp("lean", "lean", "--run", helper, w->dir, depth, (char *)NULL);
        perror("myne: cannot run Lean or Lake");
        _exit(127);
    }
    close(in[0]); close(out[1]);
    if (w->pid < 0) { close(in[1]); close(out[0]); return 0; }
    fcntl(in[1], F_SETFD, FD_CLOEXEC);
    fcntl(out[0], F_SETFD, FD_CLOEXEC);
    w->requests = fdopen(in[1], "w");
    w->replies = fdopen(out[0], "r");
    if (!w->requests) close(in[1]);
    if (!w->replies) close(out[0]);
    signal(SIGPIPE, SIG_IGN);
    return w->requests && w->replies;
#endif
}

static void stop_workers(void) {
    stop_worker(&extra);
    stop_worker(&primary);
}

static int start_worker(LeanWorker *w, const char *lake, Hash environment) {
    static int registered;
    if (!registered) { atexit(stop_workers); registered = 1; }
#ifdef _WIN32
    char parent[PATH_MAX], dir[PATH_MAX];
    DWORD len = GetTempPathA(sizeof(parent), parent);
    if (!len || len >= sizeof(parent) || !GetTempFileNameA(parent, "myn", 0, dir) ||
        !DeleteFileA(dir) || !CreateDirectoryA(dir, NULL)) return 0;
    normalize_path(dir);
#else
    char dir[] = "/tmp/myne-lean-XXXXXX";
    if (!mkdtemp(dir)) return 0;
#endif
    w->dir = xstrdup(dir);
    w->environment = environment;
    char *helper = join(dir, "analysis.lean");
    int ok = !write_all(helper, lean_hover_source, sizeof(lean_hover_source) - 1) &&
             spawn_worker(w, lake, helper);
    free(helper);
    if (!ok) stop_worker(w);
    return ok;
}

/* The source hash uses the exact bytes rendered by Myne (including CRLF).
 * The helper lists the transitive imports from Lean's actual environment. */
static Hash mix_stamp(Hash h, const char *path) {
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA data;
    memset(&data, 0, sizeof(data));
    if (GetFileAttributesExA(path, GetFileExInfoStandard, &data)) {
        h = mix(h, &data.ftLastWriteTime, sizeof(data.ftLastWriteTime));
        h = mix(h, &data.nFileSizeHigh, sizeof(data.nFileSizeHigh));
        return mix(h, &data.nFileSizeLow, sizeof(data.nFileSizeLow));
    }
#endif
    long long value = stamp(path);
    return mix(h, &value, sizeof(value));
}

static Hash environment_key(char **lake) {
    Hash h = mix_string(HASH_INIT, lean_hover_source);
    const char *vars[] = {"PATH", "ELAN_TOOLCHAIN", "ELAN_HOME", "LEAN_PATH", "LEAN_SRC_PATH",
                          "LEAN_SYSROOT", "LEAN_MANUAL_ROOT", "LAKE_HOME", "LD_LIBRARY_PATH",
                          "DYLD_LIBRARY_PATH"};
    for (size_t i = 0; i < sizeof(vars)/sizeof(*vars); i++) {
        const char *v = getenv(vars[i]);
        h = mix_string(h, v ? v : "");
    }
    const char *elan = getenv("ELAN_HOME");
    const char *home = getenv("HOME");
#ifdef _WIN32
    if (!home) home = getenv("USERPROFILE");
#endif
    char *settings = elan ? join(elan, "settings.toml") :
                     home ? join(home, ".elan/settings.toml") : NULL;
    if (settings) { h = mix_stamp(h, settings); free(settings); }
    char *dir = xstrdup(basedir);
    for (;;) {
        const char *names[] = {"lakefile.lean", "lakefile.toml", "lake-manifest.json", "lean-toolchain"};
        for (size_t i = 0; i < sizeof(names)/sizeof(*names); i++) {
            char *p = join(dir, names[i]);
            char *contents = read_all(p);
            h = mix_string(h, contents ? "present" : "missing");
            if (contents) {
                h = mix_string(h, contents);
                if (!*lake && i < 2) *lake = xstrdup(dir);
                free(contents);
            }
            free(p);
        }
        char *slash = strrchr(dir, '/');
        if (!slash || slash == dir) break;
        *slash = 0;
    }
    free(dir);
    return mix_string(h, basedir);
}

/* Only mutable inputs reach this table. All chapters share one snapshot per
 * build. Keep it until the next build so watch mode can poll these exact paths. */
typedef struct InputStamp {
    struct InputStamp *next;
    char *path;
    Hash value;
} InputStamp;
static InputStamp *inputs[257];

static Hash input_stamp(const char *path) {
    size_t bucket = mix_string(HASH_INIT, path) % (sizeof(inputs) / sizeof(*inputs));
    for (InputStamp *p = inputs[bucket]; p; p = p->next)
        if (!strcmp(p->path, path)) return p->value;
    InputStamp *p = xmalloc(sizeof(*p));
    p->path = xstrdup(path);
    p->value = mix_stamp(HASH_INIT, path);
    p->next = inputs[bucket];
    inputs[bucket] = p;
    return p->value;
}

static void clear_stamps(void) {
    for (size_t i = 0; i < sizeof(inputs) / sizeof(*inputs); i++) {
        while (inputs[i]) {
            InputStamp *p = inputs[i];
            inputs[i] = p->next;
            free(p->path);
            free(p);
        }
    }
}

int lean_watch_inputs_changed(void) {
    int changed = 0;
    for (size_t i = 0; i < sizeof(inputs) / sizeof(*inputs); i++) {
        for (InputStamp *p = inputs[i]; p; p = p->next) {
            Hash now = mix_stamp(HASH_INIT, p->path);
            if (now != p->value) changed = 1;
            p->value = now;
        }
    }
    return changed;
}

Hash lean_watch_environment(int local_build_only) {
    if (!(lean_hover_enabled || elaborated_dependency_graph)) return 0;
    char *lake = NULL;
    Hash h = environment_key(&lake);
    if (local_build_only) h = local_build_fingerprint(lake);
    free(lake);
    return h;
}

static Hash mix_input(Hash h, const char *path) {
    Hash stamp_hash = input_stamp(path);
    return mix(h, &stamp_hash, sizeof(stamp_hash));
}

static Hash records_signature(char *records, size_t *prefix_len) {
    Hash h = mix_string(HASH_INIT, records);
    char *p = records;
    while (!strncmp(p, "MYNE_INPUT\t", 11) || !strncmp(p, "MYNE_IMPORT\t", 12)) {
        int module = !strncmp(p, "MYNE_IMPORT\t", 12);
        char *path = strchr(p, '\t') + 1, *end = strchr(path, '\n');
        if (!end) break;
        *end = 0;
        h = mix_input(h, path);
        if (module && ends(path, ".olean")) {
            const char *parts[] = {".olean.private", ".olean.server", ".ir", ".ir.sig"};
            Buf part = {0};
            size_t base = strlen(path) - strlen(".olean");
            addn(&part, path, base);
            for (size_t i = 0; i < sizeof(parts)/sizeof(*parts); i++) {
                part.n = base;
                add(&part, parts[i]);
                h = mix_input(h, part.s);
            }
            free(part.s);
        }
        *end = '\n';
        p = end + 1;
    }
    if (prefix_len) *prefix_len = (size_t)(p - records);
    return h;
}

static Hash source_key(Hash env, int file, const char *mode) {
    return mix_string(mix_string(mix_string(env, files[file].rel), mode), files[file].data);
}

static const char *analysis_mode(int file, int with_deps) {
    if (!files[file].hover_ranges.n) return "deps";
    return with_deps ? "both" : "hover";
}

/* An including chapter can change the visible ranges without editing the file.
 * Dependency records cover the whole file regardless of that selection. */
static Hash hover_key(int file) {
    Buf *ranges = &files[file].hover_ranges;
    Hash h = mix(HASH_INIT, &lean_hover_depth, sizeof(lean_hover_depth));
    return mix(h, ranges->s, ranges->n);
}

/* Keep the presets side by side. Only mixed files have different recursive
 * results at -a2 and -a3. Custom positive depths share one extra slot. */
enum { HOVER_SINGLE, HOVER_RECURSIVE, HOVER_RECURSIVE_MAIN, HOVER_BOUNDED, HOVER_VARIANTS };

static int hover_variant(int file) {
    if (!files[file].hover_ranges.n || lean_hover_depth == 1) return HOVER_SINGLE;
    if (lean_hover_depth > 1) return HOVER_BOUNDED;
    return files[file].skipped_appendix_hovers ? HOVER_RECURSIVE_MAIN : HOVER_RECURSIVE;
}

static char *entry_path(const char *dir, int file, const char *mode, int variant) {
    Hash id = mix_string(mix_string(HASH_INIT, files[file].rel), mode);
    if (variant != HOVER_SINGLE) id = mix(id, &variant, sizeof(variant));
    char name[32];
    snprintf(name, sizeof(name), "%016llx.cache", id);
    return join(dir, name);
}

/* A partial or stale entry is a miss. */
static int restore(const char *path, Hash key, int file, int *imports_changed) {
    char *entry = read_all(path);
    if (!entry) return 0;
    Hash previous, signature, ranges;
    char *records = strchr(entry, '\n');
    int hit = 0;
    if (records && sscanf(entry, "MYNE3 %llx %llx %llx", &previous, &signature, &ranges) == 3) {
        records++;
        if (records_signature(records, NULL) != signature) *imports_changed = 1;
        else if (previous == key && (!files[file].hover_ranges.n || ranges == hover_key(file))) {
            dependency_parse_lean_output(records, file);
            if (files[file].hover_ranges.n) lean_hover_sort(file);
            hit = 1;
        }
    }
    free(entry);
    return hit;
}

static void save_entry(LeanWorker *w, const char *path, Hash key, int file, char *records) {
    char header[80], suffix[48];
    size_t prefix;
    Hash signature = records_signature(records, &prefix);
    snprintf(header, sizeof(header), "MYNE3 %016llx %016llx %016llx\n", key, signature, hover_key(file));
    /* The worker retains only its last imported environment. Check its inputs
     * independently of the disk cache, even if that entry is later removed. */
    free(w->inputs);
    w->inputs = slice(records, prefix);
    w->input_signature = records_signature(w->inputs, NULL);
#ifdef _WIN32
    snprintf(suffix, sizeof(suffix), ".%lu.tmp", (unsigned long)GetCurrentProcessId());
#else
    snprintf(suffix, sizeof(suffix), ".%ld.tmp", (long)getpid());
#endif
    Buf tmp = {0}; add(&tmp, path); add(&tmp, suffix);
    FILE *f = fopen(tmp.s, "wb");
    int ok = 0;
    if (f) {
        ok = fputs(header, f) >= 0 && fputs(records, f) >= 0;
        if (fclose(f)) ok = 0;
    }
#ifdef _WIN32
    if (ok) ok = MoveFileExA(tmp.s, path, MOVEFILE_REPLACE_EXISTING) != 0;
#else
    if (ok) ok = rename(tmp.s, path) == 0;
#endif
    if (!ok) { unlink(tmp.s); fprintf(stderr, "myne: warning: could not cache Lean analysis in %s\n", path); }
    free(tmp.s);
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

typedef struct {
    unsigned done, total;
    int file;
} HoverProgress;

/* Each process owns its pipes and scratch directory. Only the Lean request
 * runs concurrently; cache signatures, rendering records and progress share
 * the lock. Consume completed records in document order. */
typedef struct {
    pthread_mutex_t lock;
    const int *misses;
    int with_deps;
    char **paths;
    Hash env;
    int count, next, done, parsed, bad, cacheable, redraw;
    double start;
    int drawn;
    HoverProgress hovers[2];
    char *records[MAX_FILES];
} AnalysisBatch;

typedef struct {
    AnalysisBatch *batch;
    LeanWorker *worker;
    int index;
} AnalysisLane;

static void progress_bar(const char *label, unsigned done, unsigned total, const char *unit) {
    int filled = (int)(16ULL * done / total);
    fprintf(stderr, "myne: %s [%.*s%.*s] %u/%u %s (%u%%)",
            label, filled, "################", 16 - filled, "................",
            done, total, unit, (unsigned)(100ULL * done / total));
}

static void clear_progress(AnalysisBatch *b) {
    if (b->redraw) {
        for (int i = 0; i < b->drawn; i++) fputs("\033[F\033[2K", stderr);
    }
    b->drawn = 0;
}

/* Keep the file count and up to two active hover bars together on a terminal.
 * In logs, only append the line that changed. */
static void analysis_progress(AnalysisBatch *b, const HoverProgress *changed) {
    clear_progress(b);
    if (b->redraw || !changed) {
        progress_bar("Lean analysis", b->done, b->count, "files");
        if (b->done < b->count) {
            if (b->done && b->start >= 0) {
                double elapsed = analysis_time() - b->start;
                if (elapsed >= 0) {
                    double remaining = elapsed * (b->count - b->done) / b->done;
                    fprintf(stderr, ", ~%.0fs left", remaining < 1 ? 1.0 : remaining);
                }
            }
            fprintf(stderr, ": %s", files[b->misses[b->parsed]].rel);
        }
        fputc('\n', stderr);
        b->drawn++;
    }
    for (int i = 0; i < 2; i++) {
        const HoverProgress *h = &b->hovers[i];
        if (!h->total || (!b->redraw && h != changed)) continue;
        progress_bar("Lean hovers", h->done, h->total, "targets");
        fprintf(stderr, ": %s\n", files[h->file].rel);
        b->drawn++;
    }
    fflush(stderr);
}

static char *analyze_one(AnalysisBatch *b, LeanWorker *w, int file) {
    char *original = join(basedir, files[file].rel);
    char *path = join(w->dir, "original"), *snapshot = join(w->dir, "snapshot");
    char *records = join(w->dir, "records"), *result = NULL;
    unlink(records);
    if (!write_all(path, original, strlen(original)) &&
        !write_all(snapshot, files[file].data, strlen(files[file].data)) &&
        fprintf(w->requests, "%s%s%s%s%s\n", b->cacheable ? "" : "no-cache ",
                lean_incremental && b->cacheable && w == &primary ? "watch " : "",
                lean_workers == 2 && b->count == 1 ? "parallel " : "",
                files[file].hover_ranges.s ? files[file].hover_ranges.s : "",
                analysis_mode(file, b->with_deps)) >= 0 && !fflush(w->requests)) {
        char line[256];
        while (fgets(line, sizeof(line), w->replies)) {
            line[strcspn(line, "\r\n")] = 0;
            if (!strcmp(line, "MYNE_ERROR")) break;
            if (!strcmp(line, "MYNE_OK")) { result = read_all(records); break; }
            unsigned done, total;
            if (sscanf(line, "MYNE_REUSED\t%u", &done) == 1) {
                pthread_mutex_lock(&b->lock);
                clear_progress(b);
                fprintf(stderr, "myne: reused %u Lean hover targets in %s\n", done, files[file].rel);
                if (b->redraw) analysis_progress(b, NULL);
                pthread_mutex_unlock(&b->lock);
            } else if (sscanf(line, "MYNE_HOVERS\t%u\t%u", &done, &total) == 2 && total && done <= total) {
                pthread_mutex_lock(&b->lock);
                HoverProgress *h = &b->hovers[w == &extra];
                /* Limit redirected output to milestones, even on very long proofs. */
                int show = b->redraw || !done || done == total || 10ULL * done / total !=
                           10ULL * h->done / total;
                *h = (HoverProgress){done, total, file};
                if (show && b->bad < 0) analysis_progress(b, h);
                if (done == total) h->total = 0;
                pthread_mutex_unlock(&b->lock);
            } else if (*line) fprintf(stderr, "%s\n", line);
        }
    }
    unlink(path); unlink(snapshot); unlink(records);
    free(path); free(snapshot); free(original); free(records);
    return result;
}

static void accept_records(AnalysisBatch *b, LeanWorker *w, int index, char *records) {
    int file = b->misses[index];
    if (b->cacheable)
        save_entry(w, b->paths[file], source_key(b->env, file, analysis_mode(file, b->with_deps)),
                   file, records);
    b->records[index] = records;
    while (b->parsed < b->count && b->records[b->parsed]) {
        int i = b->parsed++, f = b->misses[i];
        dependency_parse_lean_output(b->records[i], f);
        if (files[f].hover_ranges.n) lean_hover_sort(f);
        free(b->records[i]);
        b->records[i] = NULL;
    }
    b->done++;
    if (b->done < b->count && b->bad < 0) analysis_progress(b, NULL);
}

static void *run_lane(void *arg) {
    AnalysisLane *lane = arg;
    AnalysisBatch *b = lane->batch;
    for (int i = lane->index; i < b->count;) {
        char *records = analyze_one(b, lane->worker, b->misses[i]);
        pthread_mutex_lock(&b->lock);
        if (records) accept_records(b, lane->worker, i, records);
        else if (b->bad < 0) b->bad = i;
        i = b->bad < 0 ? b->next++ : b->count;
        pthread_mutex_unlock(&b->lock);
    }
    return NULL;
}

static void analyze_misses(const int *misses, int count, int with_deps, int cacheable,
                           char **paths, char *lake, Hash env) {
    AnalysisBatch batch = {.lock = PTHREAD_MUTEX_INITIALIZER, .misses = misses, .count = count,
                           .with_deps = with_deps, .cacheable = cacheable, .paths = paths, .env = env,
                           .bad = -1, .redraw = can_redraw_progress(), .start = analysis_time()};
    analysis_progress(&batch, NULL);
    char *manifest = lake ? join(lake, "lake-manifest.json") : NULL;
    int bootstrap = manifest && !primary.dir && stamp(manifest) == -1;
    free(manifest);
    if (!primary.dir && !start_worker(&primary, lake, env)) {
        die("cannot start Lean analysis worker");
        goto finish;
    }

    /* Full recursive analysis of a large project can retain allocator arenas
     * from earlier files. Opt in to a fresh helper per file; disk records and
     * the document analysis level are unchanged. This mode is intentionally
     * serial and not used by watch or ordinary builds. */
    if (lean_fresh_workers) {
        for (int i = 0; i < count; i++) {
            if (!primary.dir && !start_worker(&primary, lake, batch.env)) {
                batch.bad = i;
                break;
            }
            char *records = analyze_one(&batch, &primary, misses[i]);
            if (!records) { batch.bad = i; break; }
            if (i == 0 && bootstrap)
                primary.environment = batch.env = environment_key(&lake);
            accept_records(&batch, &primary, i, records);
            stop_worker(&primary);
        }
        goto finish;
    }

    /* In a new workspace, let the first Lake process create the manifest
     * before starting a second Lake process or writing any cache keys. */
    if (bootstrap) {
        char *records = analyze_one(&batch, &primary, misses[0]);
        if (!records) { batch.bad = 0; goto finish; }
        primary.environment = batch.env = environment_key(&lake);
        batch.next = 1;
        accept_records(&batch, &primary, 0, records);
    }

    AnalysisLane first = {&batch, &primary, batch.next++};
    AnalysisLane second = {&batch, &extra, batch.next};
    pthread_t thread;
    int parallel = 0;
    if (lean_workers == 2 && batch.next < count && start_worker(&extra, lake, batch.env)) {
        batch.next++;
        parallel = pthread_create(&thread, NULL, run_lane, &second) == 0;
        if (!parallel) batch.next--;
    }
    run_lane(&first);
    if (parallel) pthread_join(thread, NULL);
    stop_worker(&extra); /* Release the extra import environment between watch builds. */

finish:
    if (batch.bad >= 0) {
        die("Lean elaboration failed for %s", files[misses[batch.bad]].rel);
        stop_worker(&primary);
    }
    for (int i = batch.parsed; i < count; i++) free(batch.records[i]);
    if (!failed) analysis_progress(&batch, NULL);
    pthread_mutex_destroy(&batch.lock);
}

void lean_analyze_files(const int *queue, int total, int with_deps) {
    clear_stamps();
    if (!total) return;
    char *lake = NULL, *dir = join(output, ".myne-analysis");
    Hash env = environment_key(&lake);
    char *paths[MAX_FILES] = {0};
    int misses[MAX_FILES], count = 0, changed = 0;
    int cacheable = lean_cache_enabled && !mkdirs(dir);
    if (lean_cache_enabled && !cacheable) fprintf(stderr, "myne: warning: cannot create analysis cache %s\n", dir);
    for (int i = 0; i < total; i++) {
        int file = queue[i];
        if (!cacheable) { misses[count++] = file; continue; }
        const char *mode = analysis_mode(file, with_deps);
        int variant = hover_variant(file);
        paths[file] = entry_path(dir, file, mode, variant);
        if (restore(paths[file], source_key(env, file, mode), file, &changed)) continue;
        if (strcmp(mode, "both")) {
            /* Dependency-only requests can use any combined result. */
            Hash key = source_key(env, file, "both");
            int hit = 0, end = files[file].hover_ranges.n ? variant + 1 : HOVER_VARIANTS;
            for (int v = variant; v < end && !hit; v++) {
                char *both = entry_path(dir, file, "both", v);
                hit = restore(both, key, file, &changed);
                free(both);
            }
            if (hit) continue;
        }
        misses[count++] = file;
    }
    if (primary.dir && (primary.environment != env || changed ||
        (primary.inputs && records_signature(primary.inputs, NULL) != primary.input_signature)))
        stop_worker(&primary);
    if (count != total) fprintf(stderr, "myne: reused Lean analysis for %d/%d files\n", total - count, total);
    if (count) analyze_misses(misses, count, with_deps, cacheable, paths, lake, env);
    for (int i = 0; i < total; i++) free(paths[queue[i]]);
    free(lake); free(dir);
}
