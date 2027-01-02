#ifndef MYNE_INTERNAL_H
#define MYNE_INTERNAL_H

#ifndef _WIN32
#define _DARWIN_C_SOURCE
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#endif
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#endif
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stringzilla/find.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#include <io.h>
#include <process.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <strings.h>
#define mkdir(path, mode) _mkdir(path)
#define lstat(path, st) stat(path, st)
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#define getcwd _getcwd
#define access _access
typedef SOCKET myne_socket;
#define socket_close(s) closesocket(s)
#define SOCKET_INVALID INVALID_SOCKET
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
typedef int myne_socket;
#define socket_close(s) close(s)
#define SOCKET_INVALID (-1)
#endif

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif
#ifdef _WIN32
void normalize_path(char *path);
int is_reparse_point(const char *path);
char *myne_realpath(const char *path, char *resolved);
#define realpath myne_realpath
#endif
#define MAX_FILES 256
#define MAX_PAGES 128
#define MAX_SEGS 4096
#define MAX_BIB 512

enum { SEG_TEXT, SEG_CODE, SEG_BOX_OPEN, SEG_BOX_CLOSE, SEG_APPENDIX_START };

enum { LEAN_CODE, LEAN_DEF, LEAN_LEMMA, LEAN_THEOREM, LEAN_COROLLARY };
typedef enum {
    REVIEW_NOT_RECORDED, REVIEW_PENDING, REVIEW_REVIEWED, REVIEW_CHANGES_REQUESTED
} HumanReviewStatus;

/* Buffers own their storage. The document arrays are reset before each build. */
typedef struct {
    char *s;
    size_t n, cap;
} Buf;

typedef struct {
    size_t header, end, next;
} LeanCapture;

typedef struct {
    char *rel, *data, *tex, *appendix_tex;
    Buf hover_ranges;
    LeanCapture *captures;
    size_t ncaptures;
    int lean, state, has_boxes, for_tex, skipped_appendix_hovers;
    long long stamp;
} File;

typedef struct {
    int kind;
    char *s;
    char *doc_name, *doc_nl, *doc_formula;
    char *label;
    int file, capture, declaration_kind, hover, page;
    char *capture_body;
    size_t first_line, last_line;
    size_t source_offset;
    HumanReviewStatus statement_review, proof_review;
} Segment;

typedef struct {
    char *title, *slug, *number;
    Buf body, byline, notes, toc;
    int toc_count, citation_count, has_proofs;
    int part, heading;
    int appendix_group, appendix, references;
} Page;

typedef struct {
    char *name, *source, *slug, *doc_name, *doc_nl, *doc_formula, *resolved_name;
    int kind, segment, page, file, graph_id, main_declaration;
    size_t offset;
} DependencyNode;

typedef struct {
    char *name, **deps;
    int file, ndeps, cap;
} LeanDependencyDecl;

typedef struct {
    char *key, *author, *title, *editor, *venue, *year, *url, *doi;
    int number;
} Bib;

enum { CITE_NONE, CITE_MARKER, CITE_TEXT, CITE_AUTHOR, CITE_YEAR, CITE_YEAR_PAREN, CITE_TITLE };
typedef struct {
    int kind;
    char *keys;
    const char *before, *after;
    size_t before_len, after_len;
} Citation;

typedef struct {
    char *from, *to;
} Mapping;

typedef struct {
    char *from;
    int kind;
} DeclarationMapping;


extern File files[MAX_FILES];
extern int nfiles;
extern Segment segs[MAX_SEGS], appendix_segs[MAX_SEGS];
extern int nsegs, nappendix_segs, appendix_capture;
extern Page pages[MAX_PAGES];
extern int npages, current, part, bib_page;
extern DependencyNode dependency_nodes[MAX_SEGS];
extern int ndependency_nodes;
extern LeanDependencyDecl *lean_dependency_decls;
extern int nlean_dependency_decls, lean_dependency_cap;
extern unsigned char *dependency_edge_cache;
extern int dependency_edge_width, elaborated_dependency_graph;
extern int web_analysis_level, lean_hover_enabled, lean_hover_depth;
extern int formula_hover_enabled, appendix_hover_enabled;
extern int lean_cache_enabled, lean_workers, lean_incremental, lean_fresh_workers;
extern Bib bibs[MAX_BIB];
extern int nbibs, ncites;
extern Mapping maps[64];
extern int nmaps;
extern DeclarationMapping declaration_maps[64];
extern int ndeclaration_maps;
extern char basedir[PATH_MAX], output[PATH_MAX];
extern char *root, *format, *style, *tex_root, *page_heading, *bibcfg[64];
extern int nbibcfg;
extern int live, port, failed, root_index, tex_root_index;
extern int dark_mode_toggle, page_heading_level, web_table_of_contents, web_collapsible_sidebar;
extern int web_show_human_review, web_graph_lean_labels, web_hide_proofs;
extern int web_reference_publication_venue, web_reference_editors;
extern int web_reference_editors_only_without_authors;
extern int web_reference_et_al_after;
extern int chapter_number, section_number, subsection_number, subsubsection_number;
extern int chapter_active, statement_number;
extern char statement_scope[64];
extern volatile unsigned long epoch;
extern pthread_mutex_t epoch_lock;
extern int nfoot;
extern char *doc_title;
extern char *doc_author;

void add(Buf *b, const char *s);
void addn(Buf *b, const char *s, size_t n);
int arg_at(const char *s, size_t n, size_t *pos, char **arg);
int asset(const char *s);
void ch(Buf *b, char c);
void clear_project(void);
void lean_hover_clear(void);
void lean_hover_parse_line(char *line, int file);
void lean_hover_sort(int file);
size_t lean_hover_start(int file, size_t start);
void lean_hover_apps(Buf *b, int file, size_t first, size_t end);
typedef struct {
    const char *step_goals, *goal_ranges;
    size_t start, end, doc, value;
    int binder;
} HoverSpan;
size_t lean_hover_pick(int file, size_t block_end, size_t pos, size_t limit,
                       size_t *first, HoverSpan *span);
void lean_hover_attrs(Buf *b, int file, size_t value, size_t doc, int binder);
void lean_hover_ranges(Buf *b, int file, const char *attr, const char *ranges);
void lean_hover_render_docs(void);
int lean_doc_hover(Buf *name, Buf *body, const char *text);
void hover_doc_html(Buf *b, const char *text);
void formatted_hover_html(Buf *b, const char *title, const char *body);
int copy_file(const char *src, const char *dst);
void dependency_collect(void);
char *lean_next_name(const char *source, size_t n, size_t *cursor);
int dependency_edge(int from, int to);
void dependency_elaborate(void);
void lean_analyze_files(const int *queue, int total, int with_deps);
void dependency_parse_lean_output(char *records, int file);
void dependency_prune(void);
void die(const char *fmt, ...);
char *document_pdf_name(void);
int ends(const char *s, const char *e);
void escape(Buf *b, const char *s);
void escape_latex_text(Buf *b, const char *s);
void escape_latex_refs(Buf *b, const char *s, int link);
void resolve_ref_buffer(Buf *body);
int file_index(const char *rel);
const char *finds(const char *s, size_t n, const char *pat);
int skip_project_entry(const char *name);
unsigned long long project_fingerprint(void);
unsigned long long local_build_fingerprint(const char *lake);
unsigned long long lean_watch_environment(int fallback);
int lean_watch_inputs_changed(void);
void flatten(int id, int depth);
int gather(const char *rel, int for_tex);
int graphic_at(const char *s, size_t n, size_t i, size_t *end, char **arg);
const char *heading_name(int type);
int tex_reference_at(const char *s, size_t n, size_t i, size_t *end, char **arg);
int tex_is_escaped(const char *s, size_t i);
int tex_citation_at(const char *s, size_t n, size_t i, size_t *end, Citation *out);
int bibliography_at(const char *s, size_t n, size_t i, size_t *end, char **arg);
int lean_doc_at(const char *s, size_t n, size_t i);
size_t lean_doc_close(const char *s, size_t n, size_t i);
size_t lean_skip_non_doc(const char *s, size_t n, size_t i);
int lean_modifier(const char *s, size_t n);
int lean_declaration_kind(const char *s, size_t n);
void lean_find_captures(File *f);
const LeanCapture *lean_capture_at(const File *f, size_t header);
int document_text_next(const File *f, size_t n, size_t *cursor, size_t *start, size_t *end);
int include_at(const char *s, size_t n, size_t i, size_t *end, char **arg);
char *join(const char *a, const char *b);
void load_bibliographies(int file_limit);
void missing_bibliography(const char *source, const char *contents, size_t offset,
                          const char *ref, const char *path);
void load_config(const char *path);
int parse_analysis_level(const char *value, const char *option);
int mkdirs(const char *path);
char *path_from(const char *from, const char *ref);
void project_assets(const char *rel, const char *html, const char *tex, int depth);
char *project_rel(const char *path);
char *read_all(const char *path);
void remove_tree(const char *path);
char *resolve(const char *from, const char *ref);
char *slice(const char *s, size_t n);
long long stamp(const char *path);
int start_server(void);
int structural(const char *name);
void translate_parallel(void);
char *trim(char *s);
void unpack_katex(const char *dir);
int write_all(const char *path, const char *s, size_t n);
int render_html_document(void);
void write_html(const char *dir);
void write_tex(const char *dir);
void *xmalloc(size_t n);
char *xstrdup(const char *s);
const char *myne_embedded_style(void);
const char *myne_embedded_graph(void);
int write_runtime(const char *path);

#endif
