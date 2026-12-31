#include "myne_internal.h"

/* Generated appendix pages share their group's heading level. References and
 * the group itself always start new branches, regardless of indentation. */
static int nav_child(int parent, int child) {
    if (pages[parent].appendix_group) return pages[child].appendix;
    return !pages[parent].references && !pages[child].references &&
           !pages[child].appendix_group && pages[child].heading > pages[parent].heading;
}

static void nav_entries(Buf *b, int first, int end, int active, int root_heading) {
    for (int i = first; i < end;) {
        int next = i + 1;
        if (web_collapsible_sidebar) {
            while (next < end && nav_child(i, next)) next++;
        }
        if (next > i + 1) {
            add(b, i <= active && active < next ? "<details open>" : "<details>");
            add(b, "<summary>");
        }
        add(b, "<a class=\"");
        if (i == active) {
            add(b, "active ");
        }
        int category = pages[i].references || pages[i].appendix_group;
        int depth = (pages[i].references ? page_heading_level : pages[i].heading) -
                    root_heading;
        if (depth < 0) {
            depth = 0;
        } else if (depth > 4) {
            depth = 4;
        }
        char nav_class[100];
        snprintf(nav_class, sizeof(nav_class), "nav-entry nav-depth-%d heading-%s%s%s ", depth,
                 heading_name(pages[i].heading),
                 pages[i].appendix_group ? " appendix-group" : "",
                 pages[i].references ? " references-group" : "");
        add(b, nav_class);
        if (pages[i].heading == 2 && !category) {
            add(b, "part");
        }
        add(b, "\" href=\"");
        escape(b, pages[i].slug);
        ch(b, '"');
        if (i == active) add(b, " aria-current=\"page\"");
        ch(b, '>');
        if (pages[i].number) {
            add(b, "<span class=heading-number>");
            escape(b, pages[i].number);
            add(b, "</span> ");
        }
        escape_latex_refs(b, pages[i].title, 0);
        add(b, "</a>");
        if (next > i + 1) {
            add(b, "</summary><div>");
            nav_entries(b, i + 1, next, active, root_heading);
            add(b, "</div></details>");
        }
        i = next;
    }
}

static void nav_html(Buf *b, int active) {
    int root_heading = 7;
    for (int i = 1; i < npages; i++) {
        if (!pages[i].appendix_group && pages[i].heading >= 2 &&
            pages[i].heading < root_heading) {
            root_heading = pages[i].heading;
        }
    }
    if (root_heading == 7) {
        root_heading = page_heading_level;
    }
    add(b, "<nav class=toc-nav aria-label=\"Table of contents\"");
    if (web_collapsible_sidebar) add(b, " id=sidebar");
    add(b, "><a class=nav-title href=\"index.html\"");
    if (active == 0 && (npages > 1 || web_collapsible_sidebar)) add(b, " aria-current=\"page\"");
    ch(b, '>');
    escape_latex_refs(b, doc_title ? doc_title : "Myne", 0);
    add(b, "</a>");
    if (npages > 1) nav_entries(b, 1, npages, active, root_heading);
    else if (!web_collapsible_sidebar) nav_entries(b, 0, npages, active, root_heading);
    add(b, "</nav>");
}

static void theme_toggle_html(Buf *b) {
    if (dark_mode_toggle) {
        add(b, "<button class=theme-toggle type=button role=switch aria-label=\"Color theme\" "
               "aria-checked=\"false\"><span class=theme-label>Light</span>"
               "<span class=theme-switch aria-hidden=\"true\"><span class=theme-thumb></span></span>"
               "<span class=theme-label>Dark</span></button>");
    }
}

static void page_toc_html(Buf *b, int page) {
    if (!web_table_of_contents) {
        return;
    }
    int root = page == 0;
    int root_heading = 7;
    if (root) {
        for (int j = 1; j < npages; j++) {
            if (!pages[j].appendix && !pages[j].appendix_group &&
                pages[j].heading >= 2 && pages[j].heading < root_heading) {
                root_heading = pages[j].heading;
            }
        }
        if (root_heading == 7) {
            return;
        }
    } else if (pages[page].heading < 2 || pages[page].heading >= page_heading_level) {
        return;
    }
    int child_pages = 0;
    for (int j = page + 1; j < npages; j++) {
        if (!root && (pages[j].heading <= pages[page].heading || pages[j].appendix_group)) {
            break;
        }
        if (root ? (!pages[j].appendix &&
                    (pages[j].heading == root_heading || pages[j].appendix_group))
                 : pages[j].heading == pages[page].heading + 1) {
            child_pages++;
        }
    }
    if (!child_pages && !pages[page].toc_count) {
        return;
    }
    add(b, root ? "<nav class=page-toc aria-label=\"Document contents\"><h2>Contents</h2><ul>"
                : "<nav class=page-toc aria-label=\"On this page\"><h2>Contents</h2><ul>");
    if (pages[page].toc.s) {
        addn(b, pages[page].toc.s, pages[page].toc.n);
    }
    for (int j = page + 1; j < npages; j++) {
        if (!root && (pages[j].heading <= pages[page].heading || pages[j].appendix_group)) {
            break;
        }
        if (root ? (pages[j].appendix ||
                    (pages[j].heading != root_heading && !pages[j].appendix_group))
                 : pages[j].heading != pages[page].heading + 1) {
            continue;
        }
        add(b, "<li><a href=\"");
        escape(b, pages[j].slug);
        add(b, "\">");
        if (pages[j].number) {
            add(b, "<span class=heading-number>");
            escape(b, pages[j].number);
            add(b, "</span> ");
        }
        escape_latex_refs(b, pages[j].title, 0);
        add(b, "</a></li>");
    }
    add(b, "</ul></nav>");
}


static int has_lean_code(void) {
    for (int i = 0; i < nsegs; i++) {
        if (segs[i].kind == SEG_CODE) {
            return 1;
        }
    }
    for (int i = 0; i < nappendix_segs; i++) {
        if (appendix_segs[i].kind == SEG_CODE) {
            return 1;
        }
    }
    return 0;
}

static int has_lean_proofs(void) {
    for (int i = 0; i < npages; i++) {
        if (pages[i].has_proofs) return 1;
    }
    return 0;
}

static void header_html(Buf *b, int document_page) {
    add(b, "<header class=site-header>");
    if (document_page && web_collapsible_sidebar) {
        add(b, "<button class=\"header-action sidebar-toggle\" type=button hidden "
               "aria-controls=sidebar aria-expanded=true aria-label=\"Table of contents\">"
               "<svg aria-hidden=true width=18 height=18 viewBox=\"0 0 18 18\" fill=none "
               "stroke=currentColor stroke-width=1.5><rect x=1.5 y=2.5 width=15 height=13 rx=2 />"
               "<path d=\"M7 3v12\" /></svg><span>Contents</span></button>");
    }
    add(b, "<a class=site-title href=\"index.html\">");
    escape_latex_refs(b, doc_title ? doc_title : "Myne", 0);
    add(b, "</a><nav class=header-actions aria-label=\"Document actions\">");
    if (!strcmp(format, "both")) {
        char *pdf = document_pdf_name();
        add(b, "<a class=header-action href=\"../tex/");
        escape(b, pdf);
        add(b, "\">PDF</a>");
        free(pdf);
    }
    if (ndependency_nodes) {
        add(b, "<a class=header-action href=\"dependencies.html\">Dependency graph</a>");
    }
    if (document_page && has_lean_code()) {
        if (has_lean_proofs()) {
            add(b, "<button class=\"header-action proof-visibility-toggle\" type=button ");
            add(b, web_hide_proofs ? "aria-pressed=\"true\">Show proofs</button>"
                                   : "aria-pressed=\"false\">Hide proofs</button>");
        }
        add(b, "<button class=\"header-action code-visibility-toggle\" type=button "
               "aria-pressed=\"false\">Hide Lean code</button>");
    }
    add(b, "</nav></header>");
}


/* Small diagrams keep native SVG paths. A dense graph sends the same edges
 * as pairs of node indices for the batched renderer (or its SVG fallback). */
static int dependency_edge_payload(Buf *paths, Buf *pairs) {
    int count = 0;
    for (int i = 0; i < ndependency_nodes; i++) {
        for (int j = 0; j < ndependency_nodes; j++) {
            if (!dependency_edge(i, j)) continue;
            char text[128];
            snprintf(text, sizeof(text), "%s%d,%d", count ? "," : "", j, i);
            add(pairs, text);
            if (++count < 256) {
                snprintf(text, sizeof(text),
                         "<path class=dependency-edge data-from=\"%d\" data-to=\"%d\" "
                         "marker-end=\"url(#dep-arrow)\"></path>", j, i);
                add(paths, text);
            }
        }
    }
    return count >= 256;
}

static void dependency_graph_html(const char *dir) {
    if (!ndependency_nodes) return;
    Buf html = {0};
    add(&html, "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\"><meta "
               "name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>Dependency "
               "Graph — ");
    escape_latex_refs(&html, doc_title ? doc_title : "Myne", 0);
    add(&html, "</title>");
    if (dark_mode_toggle) {
        add(&html,
            "<script>try{let t=localStorage.getItem('myne-theme');if(t!=='light'&&t!=='dark')"
            "t=matchMedia('(prefers-color-scheme: dark)').matches?'dark':'light';"
            "document.documentElement.dataset.theme=t}catch(_){}</script>");
    }
    add(&html, "<link rel=\"stylesheet\" href=\"style.css\"><link rel=\"stylesheet\" "
               "href=\"katex/katex.min.css\"><script defer src=\"katex/katex.min.js\"></script>"
               "<script defer src=\"katex/contrib/auto-render.min.js\"></script><script defer "
               "src=\"runtime.js\"></script>");
    if (ends(style, ".css")) {
        add(&html, "<link rel=\"stylesheet\" href=\"custom.css\">");
    }
    Buf paths = {0}, pairs = {0};
    int batch = dependency_edge_payload(&paths, &pairs);
    const char *js = myne_embedded_graph();
    char *asset = join(dir, "graph.js");
    if (write_all(asset, js, strlen(js))) die("cannot write %s", asset);
    free(asset);
    add(&html, "<script defer src=\"graph.js\"></script>");
    add(&html, "</head><body data-graph-page data-style=\"");
    escape(&html, ends(style, ".css") ? "custom" : style);
    add(&html, "\">");
    header_html(&html, 0);
    theme_toggle_html(&html);
    add(&html, "<main class=dependency-page><h1>Dependency graph</h1>");
    if (elaborated_dependency_graph) {
        add(&html, "<p class=graph-help>This graph uses Lean's elaborated types and proof terms, "
                   "including names resolved through notation and tactics.</p>");
        for (int i = 0; i < ndependency_nodes; i++) {
            if (dependency_nodes[i].resolved_name) continue;
            add(&html, "<aside class=graph-warning role=note>Myne could not resolve every "
                       "declaration name. Edges involving unresolved declarations use text "
                       "matching and may be missing or inaccurate.</aside>");
            break;
        }
    } else {
        add(&html, "<aside class=graph-warning role=note><strong>Warning: syntactic dependency "
                   "graph.</strong> Edges come from text matching and may miss dependencies "
                   "introduced by notation or tactics, or include false matches. Build with "
                   "<code>--elaborated-deps</code> for Lean's elaborated dependencies.</aside>");
    }
    add(&html, "<p class=graph-help>Arrows point from prerequisites toward the declarations "
               "they build. Only declarations in this Myne document become nodes. Click once "
               "to select a node and keep its dependencies highlighted. Right-click or press "
               "Escape to clear selection. Double-click or <span class=graph-shortcut>Ctrl-click</span> "
               "to open a declaration. Drag nodes or "
               "the background to rearrange and pan in 2D.</p><div "
               "class=dependency-toolbar role=toolbar aria-label=\"Graph controls\"><button "
               "type=button data-graph-action=zoom-out aria-label=\"Zoom out\">−</button><button "
               "type=button data-graph-action=zoom-in aria-label=\"Zoom in\">+</button><button "
               "type=button data-graph-action=fit>Fit graph</button><button type=button "
               "data-graph-action=reset>Reset layout</button><label class=graph-layout-label>Layout "
               "<select data-graph-action=layout aria-label=\"Graph layout\"><option "
               "value=layered>Layered</option><option value=sections>Section panels</option>"
               "<option value=section-layers>Layered sections</option><option value=3d>3D orbit</option>"
               "<option value=section-layers-3d>Layered sections (3D)</option></select>"
               "</label><button type=button "
               "data-graph-action=direction>Top to bottom</button>"
               "<span class=graph-orbit-controls hidden role=group aria-label=\"Orbit camera\">"
               "<button type=button data-graph-action=auto-rotate>Auto-rotate</button>"
               "<button type=button data-graph-action=left aria-label=\"Orbit left\">←</button>"
               "<button type=button data-graph-action=right aria-label=\"Orbit right\">→</button>"
               "<button type=button data-graph-action=up aria-label=\"Orbit up\">↑</button>"
               "<button type=button data-graph-action=down aria-label=\"Orbit down\">↓</button>"
               "<span>Drag to orbit · Shift-drag to pan · Scroll to zoom</span></span><span class=graph-legend>"
               "<i class=legend-definition></i> Definitions <i class=legend-lemma></i> Lemmas "
               "<i class=legend-theorem></i> Theorems <i class=legend-corollary></i> "
               "Corollaries</span></div><div "
               "class=dependency-scroll><svg class=dependency-graph role=img aria-label=\"Lean "
               "declaration dependency graph\" viewBox=\"0 0 1200 800\"><defs><marker id=\"dep-arrow\" "
               "markerUnits=\"userSpaceOnUse\" viewBox=\"0 0 8 8\" markerWidth=\"10\" markerHeight=\"10\" "
               "refX=\"8\" refY=\"4\" orient=\"auto\"><path "
               "d=\"M0,0 L8,4 L0,8 z\" class=dependency-arrow></path></marker></defs><g "
               "class=\"dependency-edges\">");
    if (!batch && paths.s) add(&html, paths.s);
    free(paths.s);
    add(&html, "</g><g class=dependency-nodes>");
    for (int i = 0; i < ndependency_nodes; i++) {
        DependencyNode *node = &dependency_nodes[i];
        const char *title = node->main_declaration ? node->doc_name : NULL;
        const char *label = title && !web_graph_lean_labels ? title : node->name;
        int width = (int)strlen(label) * 9 + 36;
        if (width < 150) width = 150;
        if (width > 320) width = 320;
        char id[24], dims[128];
        snprintf(id, sizeof(id), "decl-%d", i + 1);
        add(&html, "<a class=dependency-link href=\"");
        escape(&html, node->slug ? node->slug : "index.html");
        ch(&html, '#');
        add(&html, id);
        add(&html, "\" aria-label=\"Open ");
        escape(&html, label);
        if (title) {
            add(&html, "\" data-lean-name=\"");
            escape(&html, node->name);
        }
        add(&html, "\" data-section-id=\"");
        escape(&html, node->slug ? node->slug : "index.html");
        add(&html, "\" data-section=\"");
        escape(&html, node->page >= 0 && node->page < npages ? pages[node->page].title : "Declarations");
        add(&html, "\" data-doc-name=\"");
        escape(&html, node->doc_name ? node->doc_name : node->name);
        add(&html, "\" data-doc-nl=\"");
        escape(&html, node->doc_nl ? node->doc_nl : "");
        add(&html, "\" data-doc-formula=\"");
        escape(&html, node->doc_formula ? node->doc_formula : "");
        add(&html, "\"><g class=\"dependency-node ");
        add(&html, node->kind == LEAN_DEF ? "dependency-definition" :
                    node->kind == LEAN_LEMMA ? "dependency-lemma" :
                    node->kind == LEAN_COROLLARY ? "dependency-corollary" : "dependency-theorem");
        add(&html, "\" data-width=\"");
        snprintf(dims, sizeof(dims), "%d\" data-index=\"%d", width, i);
        add(&html, dims);
        add(&html, "\"><rect x=\"");
        snprintf(dims, sizeof(dims), "%d\" y=\"-28\" width=\"%d\" height=\"56\" rx=\"8\"/>", -width / 2, width);
        add(&html, dims);
        add(&html, "<text class=dependency-name x=\"0\" y=\"-2\">");
        escape(&html, label);
        add(&html, "</text><text class=dependency-kind x=\"0\" y=\"17\">");
        add(&html, node->kind == LEAN_DEF ? "definition"
                    : node->kind == LEAN_LEMMA ? "lemma"
                    : node->kind == LEAN_COROLLARY ? "corollary" : "theorem");
        add(&html, "</text></g></a>");
    }
    add(&html, "</g></svg></div><div class=dependency-tooltip role=tooltip hidden></div>");
    if (batch) {
        add(&html, "<script id=\"dependency-pairs\" type=\"application/json\">[");
        add(&html, pairs.s);
        add(&html, "]</script>");
    }
    free(pairs.s);
    add(&html, "</main></body></html>\n");
    resolve_ref_buffer(&html);
    char *path = join(dir, "dependencies.html");
    if (write_all(path, html.s, html.n)) die("cannot write %s", path);
    free(path);
    free(html.s);
}

void write_html(const char *dir) {
    mkdirs(dir);
    char *dst = join(dir, "katex");
    unpack_katex(dst);
    free(dst);
    char *a = join(dir, "style.css"), *b = join(dir, "runtime.js");
    if (write_all(a, myne_embedded_style(), strlen(myne_embedded_style())) || write_runtime(b)) {
        die("cannot write web assets");
    }
    free(a);
    free(b);
    int custom = ends(style, ".css");
    if (custom) {
        char *source = join(basedir, style), *target = join(dir, "custom.css");
        if (copy_file(source, target)) {
            die("cannot copy custom CSS %s", source);
        }
        free(source);
        free(target);
    }
    for (int i = 0; i < npages; i++) {
        Buf html = {0};
        add(&html, "<!doctype html><html lang=\"en\"");
        if (web_hide_proofs && has_lean_proofs()) add(&html, " data-hide-proofs=\"true\"");
        add(&html, "><head><meta charset=\"utf-8\"><meta "
                   "name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>");
        if (pages[i].number) {
            escape(&html, pages[i].number);
            ch(&html, ' ');
        }
        escape_latex_refs(&html, pages[i].title, 0);
        add(&html, " — ");
        escape_latex_refs(&html, doc_title ? doc_title : "Myne", 0);
        add(&html, "</title>");
        if (dark_mode_toggle) {
            add(&html,
                "<script>try{let t=localStorage.getItem('myne-theme');if(t!=='light'&&t!=='dark')"
                "t=matchMedia('(prefers-color-scheme: dark)').matches?'dark':'light';"
                "document.documentElement.dataset.theme=t}catch(_){}</script>");
        }
        if (has_lean_code()) {
            add(&html, "<script>try{if(localStorage.getItem('myne-hide-lean')==='true')"
                       "document.documentElement.dataset.hideLean='true'}catch(_){}</script>");
        }
        add(&html, "<link rel=\"stylesheet\" href=\"style.css\"><link rel=\"stylesheet\" "
                   "href=\"katex/katex.min.css\">");
        if (custom) {
            add(&html, "<link rel=\"stylesheet\" href=\"custom.css\">");
        }
        add(&html, "<script defer src=\"katex/katex.min.js\"></script><script defer "
                   "src=\"katex/contrib/auto-render.min.js\"></script><script defer "
                   "src=\"runtime.js\"></script></head><body data-style=\"");
        escape(&html, custom ? "custom" : style);
        add(&html, live ? "\" data-live=\"1\">" : "\" data-live=\"0\">");
        header_html(&html, 1);
        nav_html(&html, i);
        theme_toggle_html(&html);
        add(&html, "<main><h1>");
        if (pages[i].number) {
            add(&html, "<span class=heading-number>");
            escape(&html, pages[i].number);
            add(&html, "</span> ");
        }
        escape_latex_refs(&html, pages[i].title, 1);
        add(&html, "</h1>");
        if (i == 0 && pages[0].byline.n) {
            addn(&html, pages[0].byline.s, pages[0].byline.n);
        }
        addn(&html, pages[i].body.s ? pages[i].body.s : "", pages[i].body.n);
        if (pages[i].heading == 2) {
            add(&html, "<ul class=part-list>");
            for (int j = i + 1; j < npages && pages[j].part == pages[i].part; j++) {
                add(&html, "<li><a href=\"");
                escape(&html, pages[j].slug);
                add(&html, "\">");
                if (pages[j].number) {
                    add(&html, "<span class=heading-number>");
                    escape(&html, pages[j].number);
                    add(&html, "</span> ");
                }
                escape_latex_refs(&html, pages[j].title, 0);
                add(&html, "</a></li>");
            }
            add(&html, "</ul>");
        }
        if (pages[i].appendix_group) {
            add(&html, "<ul class=part-list>");
            for (int j = i + 1; j < npages; j++) {
                if (!pages[j].appendix) {
                    continue;
                }
                add(&html, "<li><a href=\"");
                escape(&html, pages[j].slug);
                add(&html, "\">");
                escape_latex_refs(&html, pages[j].title, 0);
                add(&html, "</a></li>");
            }
            add(&html, "</ul>");
        }
        if (pages[i].notes.n) {
            add(&html, "<aside class=mobile-notes><h2>Notes</h2><ol>");
            addn(&html, pages[i].notes.s, pages[i].notes.n);
            add(&html, "</ol></aside>");
        }
        page_toc_html(&html, i);
        add(&html, "</main></body></html>\n");
        resolve_ref_buffer(&html);
        char *path = join(dir, pages[i].slug);
        if (write_all(path, html.s, html.n)) {
            die("cannot write %s", path);
        }
        free(path);
        free(html.s);
    }
    dependency_graph_html(dir);
}
