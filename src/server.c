#include "myne_internal.h"
#ifndef _WIN32
#include <sys/time.h>
#endif

static unsigned long long fingerprint_tree(const char *dir, int depth) {
    if (depth > 32) {
        return 0;
    }
    DIR *d = opendir(dir);
    if (!d) {
        return 0;
    }
    unsigned long long h = 1469598103934665603ULL;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!skip_project_entry(e->d_name)) {
            const char *child = e->d_name;
            char *path = join(dir, child);
            struct stat st;
            if (!lstat(path, &st)
#ifdef _WIN32
                && !is_reparse_point(path)
#endif
            ) {
                if (S_ISDIR(st.st_mode)) {
                    if (strcmp(path, output)) {
                        h ^= fingerprint_tree(path, depth + 1);
                    }
                } else if (S_ISREG(st.st_mode) &&
                           (asset(child) || ends(child, ".tex") || ends(child, ".lean") ||
                            ends(child, ".toml") || ends(child, ".css") ||
                            ((lean_hover_enabled || elaborated_dependency_graph) &&
                             (ends(child, ".olean") || ends(child, ".olean.private") ||
                              ends(child, ".olean.server") || ends(child, ".ir") || ends(child, ".ir.sig") ||
                              !strcmp(child, "lean-toolchain") || !strcmp(child, "lake-manifest.json"))))) {
                    unsigned long long x = (unsigned long long)stamp(path);
                    for (char *p = path; *p; p++) {
                        x = x * 1099511628211ULL + (unsigned char)*p;
                    }
                    h ^= x;
                }
            }
            free(path);
        }
    }
    closedir(d);
    return h;
}

unsigned long long project_fingerprint(void) {
    return fingerprint_tree(basedir, 0);
}

/* Before successful analysis there may be no recorded path for a missing import.
 * Allow a local Lake build to wake the watcher, without entering packages. */
unsigned long long local_build_fingerprint(const char *lake) {
    if (!lake) return 0;
    char *lib = join(lake, ".lake/build/lib/lean");
    unsigned long long h = fingerprint_tree(lib, 0);
    free(lib);
    return h;
}

static const char *mime(const char *s) {
    if (ends(s, ".html")) {
        return "text/html; charset=utf-8";
    }
    if (ends(s, ".css")) {
        return "text/css";
    }
    if (ends(s, ".js")) {
        return "application/javascript";
    }
    if (ends(s, ".woff2")) {
        return "font/woff2";
    }
    if (ends(s, ".woff")) {
        return "font/woff";
    }
    if (ends(s, ".ttf")) {
        return "font/ttf";
    }
    if (ends(s, ".png")) {
        return "image/png";
    }
    if (ends(s, ".jpg") || ends(s, ".jpeg")) {
        return "image/jpeg";
    }
    if (ends(s, ".svg")) {
        return "image/svg+xml";
    }
    if (ends(s, ".pdf")) {
        return "application/pdf";
    }
    return "application/octet-stream";
}

static void send_all(myne_socket fd, const char *s, size_t n) {
    while (n) {
#ifdef _WIN32
        int chunk = n > INT_MAX ? INT_MAX : (int)n;
        int sent = send(fd, s, chunk, 0);
#else
        ssize_t sent = send(fd, s, n, 0);
#endif
        if (sent <= 0) {
            return;
        }
        s += sent;
        n -= sent;
    }
}

/* Closing with unread request bytes can reset the connection and discard the
 * response. Read through the blank line even when headers span several reads. */
static int read_headers(myne_socket client, char *req, size_t capacity) {
    /* An idle browser connection must not block the single preview thread. */
#ifdef _WIN32
    DWORD timeout = 1000;
#else
    struct timeval timeout = {1, 0};
#endif
    if (setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout, sizeof(timeout))) {
        return 0;
    }
    size_t used = 0;
    while (used < capacity - 1) {
        int n = (int)recv(client, req + used, (int)(capacity - 1 - used), 0);
        if (n <= 0) {
            return 0;
        }
        /* The previous read may have ended partway through the delimiter. */
        size_t start = used > 3 ? used - 3 : 0;
        used += (size_t)n;
        req[used] = 0;
        if (strstr(req + start, "\r\n\r\n")) {
            return 1;
        }
    }
    return 0;
}

/* The browser polls the epoch endpoint and reloads after a successful rebuild. */
static void *server_thread(void *unused) {
    myne_socket fd = *(myne_socket *)unused;
    free(unused);
    fprintf(stderr, "myne: serving http://127.0.0.1:%d/\n", port);
    for (;;) {
        myne_socket client = accept(fd, NULL, NULL);
        if (client == SOCKET_INVALID) {
            continue;
        }
        char req[32 * 1024 + 1];
        if (!read_headers(client, req, sizeof(req)) || strncmp(req, "GET /", 5)) {
            socket_close(client);
            continue;
        }
        char *path = req + 5, *end = strchr(path, ' ');
        if (!end) {
            socket_close(client);
            continue;
        }
        *end = 0;
        if (!strcmp(path, "__myne_epoch")) {
            char body[40], head[200];
            pthread_mutex_lock(&epoch_lock);
            unsigned long value = epoch;
            pthread_mutex_unlock(&epoch_lock);
            int len = snprintf(body, sizeof(body), "%lu", value);
            int h = snprintf(head, sizeof(head),
                             "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nCache-Control: "
                             "no-store\r\nContent-Length: %d\r\nConnection: close\r\n\r\n",
                             len);
            send_all(client, head, h);
            send_all(client, body, len);
            socket_close(client);
            continue;
        }
        if (!*path) {
            path = "index.html";
        }
        int safe = path[0] != '/' && !strstr(path, "..");
        for (char *p = path; *p; p++) {
            if (!(isalnum((unsigned char)*p) || strchr("/._-", *p))) {
                safe = 0;
            }
        }
        int pdf_file = !strncmp(path, "tex/", 4) && ends(path, ".pdf");
        char *base = join(output, pdf_file ? "tex" : "html");
        char *file = safe ? join(base, pdf_file ? path + 4 : path) : NULL;
        free(base);
        struct stat st;
        FILE *f = file && !stat(file, &st) && S_ISREG(st.st_mode) ? fopen(file, "rb") : NULL;
#ifdef _WIN32
        int file_fd = f ? _fileno(f) : -1;
#else
        int file_fd = f ? fileno(f) : -1;
#endif
        if (!f || fstat(file_fd, &st) || !S_ISREG(st.st_mode)) {
            const char *msg = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n"
                              "Connection: close\r\n\r\n";
            send_all(client, msg, strlen(msg));
        } else {
            char head[300], buf[16384];
            int h = snprintf(head, sizeof(head),
                             "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: "
                             "%lld\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
                             mime(file), (long long)st.st_size);
            send_all(client, head, h);
            size_t len;
            while ((len = fread(buf, 1, sizeof(buf), f))) {
                send_all(client, buf, len);
            }
        }
        if (f) fclose(f);
        free(file);
        socket_close(client);
    }
    return NULL;
}

static int socket_error(void) {
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

static void report_socket_error(const char *operation, int error) {
#ifdef _WIN32
    fprintf(stderr, "%s: Winsock error %d\n", operation, error);
#else
    errno = error;
    perror(operation);
#endif
}

int start_server(void) {
#ifndef _WIN32
    signal(SIGPIPE, SIG_IGN);
#endif
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) {
        fprintf(stderr, "myne: WSAStartup failed\n");
        return -1;
    }
#endif
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons((unsigned short)port);
    myne_socket fd;
    for (;;) {
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd == SOCKET_INVALID) {
            report_socket_error("socket", socket_error());
            return -1;
        }
        int yes = 1;
#ifdef _WIN32
        /* SO_REUSEADDR on Windows can allow binding an occupied port. */
        if (setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&yes, sizeof(yes))) {
            report_socket_error("setsockopt", socket_error());
            socket_close(fd);
            return -1;
        }
#else
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#endif
        if (!bind(fd, (struct sockaddr *)&addr, sizeof(addr)) && !listen(fd, 16)) {
            break;
        }
        int error = socket_error();
        socket_close(fd);
#ifdef _WIN32
        int occupied = error == WSAEADDRINUSE || error == WSAEACCES;
#else
        int occupied = error == EADDRINUSE;
#endif
        if (!occupied || !addr.sin_port) {
            report_socket_error("myne serve", error);
            return -1;
        }
        fprintf(stderr, "myne: port %d unavailable; selecting another port\n", port);
        addr.sin_port = 0; /* Ask the operating system for an available port. */
    }
#ifdef _WIN32
    int addr_len = sizeof(addr);
#else
    socklen_t addr_len = sizeof(addr);
#endif
    if (getsockname(fd, (struct sockaddr *)&addr, &addr_len)) {
        report_socket_error("getsockname", socket_error());
        socket_close(fd);
        return -1;
    }
    port = ntohs(addr.sin_port);
    myne_socket *arg = xmalloc(sizeof(myne_socket));
    *arg = fd;
    pthread_t thread;
    if (pthread_create(&thread, NULL, server_thread, arg)) {
        perror("pthread_create");
        socket_close(fd);
        free(arg);
        return -1;
    }
    pthread_detach(thread);
    return 0;
}

