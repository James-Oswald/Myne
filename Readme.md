
# Myne : A Lean4 Document Platform 

Myne is a fast and light-weight Lean4 document platform for creating and managing mathematical documents in a Lean-first way. Myne is meant as an alternitive to tools like [Verso](https://verso.lean-lang.org/) and [leanblueprint](https://github.com/PatrickMassot/leanblueprint).

Myne consumes Lean4 files and LateX files, treating lean comments as part of the document content, and
integrates them seamlessly into the document structure.

Myne complies to either TeX which can be compiled with standard LaTeX tools, or Verso-esque website formats.

## Build and quick start

After cloning, run `git submodule update --init --recursive`, then `make`. The first build downloads the pinned KaTeX browser archive and verifies its SHA-256 checksum; generated `.inc` files are ignored by Git. The Makefile compiles the C modules under `src/` and links them into one executable. It uses TCC when available and otherwise uses `cc`; override with `make CC=cc` or `make CC=tcc`. On Windows, use the native MinGW-w64 toolchain (for example, MSYS2 UCRT64 GCC and Make) and run `make`; this produces `myne.exe` without Cygwin. The same source tree also builds on Unix-like systems. KaTeX, fonts, and Myne's built-in CSS and JavaScript are embedded in the executable, so the binary generates offline HTML without a separate assets directory.

From an example directory, run `../../bin/myne`. Myne reads `myne.toml` in the current directory. For example:

```sh
cd examples/basic
../../bin/myne --pdf
```

To render and compile all example projects, run `make pdfs` from the repository root. `examples/thesis` keeps the RPI TeX root, class, and command mappings while filling its chapters with excerpts from the separate Thesis repository. `examples/showcase` demonstrates the authoring features together.

When documenting a Lean declaration, see the [Lean tag glossary](#lean-tag-glossary) for the `@` tags Myne recognizes.

Generated pages are under `out/html/`, and compile-ready TeX plus local assets are under `out/tex/`. `-f html`, `-f tex`, or `-f both` selects which directory is generated. `--watch` rebuilds on source and asset changes. `--serve` implies watch mode and serves HTML at `http://127.0.0.1:8000/`, with automatic browser refresh. Serving honors the manifest's format: with `format = "both"`, Myne runs `latexmk` after each build, puts the PDF beside the generated TeX root, and serves it through the PDF link. `latexmk` must be on `PATH`; compilation failures are reported; successful HTML output may still refresh, while the last successful TeX/PDF output is preserved. Use `-f html --serve` for HTML-only previews or `--port N` to choose a preferred port. If the port is occupied, Myne automatically selects an available port and prints the actual URL. Pass `--pdf` to compile the PDF in a one-shot TeX or combined build.

Run `myne [-i root|project-directory] [-f html|tex|both] [-o outputDir] [-s plain|verso|hutter|custom.css] [--config file] [--lean-hover] [--elaborated-deps] [--lean-analysis] [--lean-workers 1|2] [--no-cache] [--pdf] [--watch] [--serve] [--port N]`. The root and custom CSS paths are relative to the manifest directory. `bibliography` accepts a `.bib` path or an array of paths. Web options belong under `[web]`; reference-specific options belong under `[web.references]`. `pageHeading` controls the deepest heading level that starts a web page and defaults to `section`. Web contents lists are enabled by default: the title page links to top-level pages, and section pages link to their immediate child pages. Set `tableOfContents = false` to hide them. LaTeX `\title` and `\author` commands appear on the web title page, followed by an `abstract` environment under an Abstract heading. References use their own top-level web page in multipage documents and remain inline in single-page documents. Publication venues are included by default. Editors are included by default only for entries without authors, where they act as the primary contributors. The contents list appears after the page's other content. The persistent light/dark slider appears at the bottom right by default; set `darkModeToggle = false` under `[web]` to hide it. `commandMap` performs literal replacements for HTML rendering only. Normal builds process Lean source text without invoking the Lean elaborator. For HTML, unsupported LaTeX commands and their braced arguments are omitted.

## GitHub Actions

Use the [Myne build action](.github/actions/build-myne/action.yml) in a workflow to compile a project into static HTML. It checks out and builds Myne, then provides the generated site's absolute path as the `site-directory` output. Set `upload-pages-artifact: true` to upload that directory for GitHub Pages. Set `project-directory` to the folder containing your Myne project; optionally set `config-file` (relative to that folder) and `output-directory` (relative to the repository workspace, default `out`). The HTML is written to `<output-directory>/html`.

To include a PDF, set `build-pdf: true` and `tex-main-file` to the main TeX file Myne generates (for example, `Final.tex`). The action generates HTML and TeX together, compiles the TeX with a prebuilt TeX Live container, copies the PDF into the HTML site, fixes the PDF links, and exposes its path as `pdf-file`. The PDF is included when `upload-pages-artifact` is true. The TeX container is downloaded on the runner; TeX packages are not installed with `apt-get` on each build. PDF builds require an Ubuntu runner with Docker and an output directory inside the workspace.

Set `lean-analysis: true` to include both Lean hover information and elaborated dependencies, or enable just one with `lean-hover: true` or `elaborated-deps: true`. Install the project’s Lean toolchain and build its imported modules before running the action.

```yaml
- uses: James-Oswald/Myne/.github/actions/build-myne@main
  with:
    project-directory: src
    output-directory: myne-out
    build-pdf: true
    tex-main-file: Final.tex
    lean-analysis: true
    upload-pages-artifact: true
```

This workflow builds the project in `docs/` and publishes it to GitHub Pages. Replace `docs` with your project folder. Enable GitHub Pages with **GitHub Actions** as the publishing source in repository settings.

```yaml
name: Publish Myne site

on:
  push:
    branches: [main]

permissions:
  contents: read

jobs:
  build:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v6
      - uses: James-Oswald/Myne/.github/actions/build-myne@main
        with:
          project-directory: docs
          upload-pages-artifact: true

  deploy:
    needs: build
    runs-on: ubuntu-latest
    permissions:
      pages: write
      id-token: write
    environment:
      name: github-pages
      url: ${{ steps.deployment.outputs.page_url }}
    steps:
      - id: deployment
        uses: actions/deploy-pages@v5
```

The generated directory can also be passed to another host's upload or deploy action through `steps.<build-step-id>.outputs.site-directory`. GitHub Pages requires `pages: write` and `id-token: write` on the deployment job; see [GitHub's Pages workflow guide](https://docs.github.com/en/pages/getting-started-with-github-pages/using-custom-workflows-with-github-pages).

`-i` also accepts a project directory. For example, `./bin/myne -i examples/basic --serve` loads `examples/basic/myne.toml` and serves that project's output from the repository root.

## Visual Studio Code extension

The [Myne KaTeX Preview extension](vscode-extension/README.md) opens a live side preview for Lean, Markdown, and LaTeX files. It renders inline and display math with KaTeX and works offline. To package it as a VSIX, run `npm run prepare-assets` from `vscode-extension/` to build the browser assets from the KaTeX submodule, then run `vsce package` there. Generated packaging assets are Git-ignored.

For a Lean `/-- ... -/` comment attached to a `def`, `lemma`, `theorem`, `corollary`, or `instance`, HTML places the comment and highlighted declaration inside one box. Instances are treated as theorems by default. TeX emits the comment in an AMS `definition`, `lemma`, `theorem`, or `corollary` environment and omits the Lean source. Module comments (`/-! ... -/`) provide document prose and can also introduce a [group of declarations](#capture-blocks).

When generating TeX from Lean documentation, Myne translates common Unicode math symbols inside `$...$`, `$$...$$`, `\(...\)`, and `\[...\]` into LaTeX commands. This includes Greek letters, operators, relations, arrows, set symbols, and common superscripts and subscripts; Unicode outside math delimiters is preserved.

## Development and tests

From the repository root:

```sh
git submodule update --init --recursive
make CC=cc
python3 -m unittest discover -s tests -v
```

The end-to-end suite exercises actual CLI builds, mixed Lean/TeX inputs,
HTML/reference rendering and watch/serve. Node.js, Lean 4 and
`latexmk` with a working TeX Live installation enable the corresponding
optional tests; the suite reports skipped tests explicitly. For full
verification, install all three and confirm none are skipped.
The CI workflow runs the integration suite and separately checks the
composite GitHub Action's PDF publication path.

## Usage / Features

Myne can be run at the command line using the myne command. Myne can be configured using a `myne.toml` configuration file or passing configuration options directly as command line arguments.

### Rendering
Myne's main feature is rendering Lean4 and LaTeX content into either LaTeX or web formats. It focuses on speed and seamless integration of Lean4 code and documentation.

To use Myne from the command line, you can run `myne` command. The command will look for a `myne.toml` configuration file in the current directory by default, unless overridden by command line arguments. Configuration options for `myne.toml` are:
- `root` : Specifies the root input Lean4 or LaTeX source file. 
- `format` : Specifies the output format. Supports `tex` for LaTeX directory output and `html` for Verso-esque website output. `both` for generating both formats. Defaults to `html`.
- `outputDir` : Specifies the output directory. defaults to `./out`
- `bibliography` : Links a bibtex bibliography `.bib` file at the end of document. This is useful if root document is a `.lean` file and you dont want to add a `/-! \bibliography{...} -/` comment manually, which would otherwise be required to include the bibliography.
- `commandMap` : A dictionary mapping unsupported LaTeX commands to their replacements for web rendering. This is useful when targeting web output and certain LaTeX commands are not supported, IE, you have a special format `.cls` file that defines custom title or section commands that would otherwise disapear on web rendering if not mapped to supported HTML equivalents.
- `[declarationMap]` : Maps quoted Lean declaration prefixes to `"def"`, `"lemma"`, or `"theorem"` in both HTML and TeX. Myne matches after attributes and modifiers, requires whitespace or the declaration end after the prefix, and chooses the longest configured match before its built-in declaration names. For example, `"def∇" = "def"` and `"inductive∇" = "def"` classify custom Lean syntax as definitions.
- `[web]` : Starts the web rendering options table.
- `[web].style` : Specifies a CSS style file to be used for web output. This allows customizing the appearance of the generated HTML. Built in styles are specified without the extension, while custom styles should include a path with `.css`.
- `[web].pageHeading` : The deepest heading level that starts a new web page. Supports `part`, `chapter`, `section`, `subsection`, and `subsubsection`; defaults to `section`. The selected level and higher-level headings each start pages.
- `[web].showHumanReview` : Show statement/proof status badges where [human review tags](docs/human-review.md) are used. Defaults to `true`; set to `false` for public output without review badges.
- `[web].tableOfContents` : Show a contents list on the title page and links to immediate child pages on section pages. Defaults to `true`; set to `false` to hide the lists.
- `[web].darkModeToggle` : Set to `false` to hide the light/dark theme slider. It is shown at the bottom right by default, and the visitor's choice is shared across generated pages and saved in the browser.
- `[web.references].publicationVenue` : Include publication venues in web references. Defaults to `true`. Myne uses the first available BibTeX field among `venue`, `journal`, `booktitle`, and `publisher`.
- `[web.references].editors` : Include the BibTeX `editor` field in web references. Defaults to `true`.
- `[web.references].editorsOnlyWithoutAuthors` : Show editors only for entries that have no authors. Defaults to `true`; set it to `false` to also show editors after the title of authored works.
- `[web.references].etAlAfter` : Abbreviate BibTeX author and editor lists longer than this number with “et al.” in web references and textual citations. Defaults to `2` and must be a positive integer.
- `[web].dependencyGraph` : Use `"basic"` (the default) for fast string matching, or `"elaborated"` to ask Lean for constants in elaborated declaration types and proof terms. `--elaborated-deps` enables the same mode for one build. This slower mode requires Lean (or Lake for a Lake project) and stops the build if Lean reports an error. It connects declarations included in the Myne document; imported constants without a rendered declaration are read during elaboration but are not shown as nodes.
- `[web].leanHover` : Enable experimental Lean term types and proof states in rendered code blocks, or pass `--lean-hover` for one build. Hover over a term to see its inferred type, or a tactic to see its remaining goals. You can also focus either with Tab. Escape dismisses the tooltip. Disabled by default; TeX and PDF output are unchanged. This mode elaborates the rendered Lean source with `lean` or `lake env lean`, so build any imported modules first and use it only for trusted projects.
- The web output includes a `dependencies.html` graph of documented Lean definitions, lemmas, theorems, and corollaries when declarations are found. Basic mode infers edges by matching names as strings and displays a visible warning about missed or false dependencies; elaborated mode gets references from Lean. Definitions with no dependents are pruned repeatedly until stable; lemmas, theorems, and corollaries remain. Arrows point from dependencies toward declarations they build. The graph offers a layered layout and a Section panels layout. Layered orders declarations by dependency depth; Section panels places each document section in its own labeled, colored panel with a compact grid of declarations. Cycles are grouped into components. Hovering a node highlights its direct dependencies and shows its `@name`, `@nl` (natural language), and `@formula` annotations when present. Drag nodes to rearrange them, drag the background to pan, and use the zoom, fit, reset, layout, and direction controls. Node colors distinguish definitions, lemmas, theorems, and corollaries. Click once to keep a node selected; right-click or press Escape to clear selection. Double-click opens its declaration. The graph is linked from the page header.

Arguments:

- `-i <input-file-or-project-directory>`: Specifies a Lean4 or LaTeX root file, or loads `myne.toml` from a project directory. Defaults to the root file in the manifest.
- `-f <format>`: output format. Supports `tex` for LaTeX directory output, `html` for website output, or `both`. Defaults to `html`.
- `-o <output>`: Specifies the output directory. Defaults to `./out`
- `-s <style>`: Specifies a CSS style file to be used for web output. This allows customizing the appearance of the generated HTML. Built in styles are specified without the extension, while custom styles should include a path with `.css`
- `--config <file>`: Read a manifest other than `myne.toml`.
- `--lean-hover`: Show inferred types for terms and the remaining goals after tactics. In the HTML preview, hover over a term or tactic, or focus it with Tab.
- `--elaborated-deps`: Build the dependency graph from the constants Lean finds in declaration types and proof terms. This catches references introduced by notation or tactics that the default text search can miss. The graph links declarations shown in the document. If a name is ambiguous or has no match after Lean elaborates the file, Myne warns and uses text matching for edges involving that declaration. It skips text references that could point to multiple documented declarations. Other edges still use Lean’s results.
- `--lean-analysis`: Enable both features. This is equivalent to passing `--lean-hover --elaborated-deps`. Either spelling elaborates each relevant Lean source file once per Myne build and uses that result for both features.
- `--lean-workers 1|2`: Set the maximum number of Lean processes (default: two). Use one to limit memory or to run uncached source files in document order when their Lean commands have side effects.
- `--no-cache`: Run enabled Lean analysis fresh on every build, including watch and serve rebuilds. Myne neither reads nor writes its analysis cache.
- `--watch`: Rebuild when project files change. Asset discovery and the project watcher skip `.lake`, `.git`, and `vendor`. Keep document figures and other publishable assets outside those directories.
- `--serve`: Watch and serve HTML on localhost, with automatic refresh.
- `--port <number>`: Set the preferred serve port; defaults to 8000. If it is occupied, Myne selects an available port and prints the actual serving URL.

For example, run `myne -i examples/basic -f html --lean-analysis --serve` to preview both features. Myne uses `lean` for standalone sources and `lake env lean` in a Lake project. Build imported modules first (for example, with `lake build`); Myne does not run that step for you. These flags apply to HTML output, including the HTML part of `-f both`. A TeX-only build skips Lean analysis.

Myne caches each file’s analysis under `<outputDir>/.myne-analysis/`, outside the published HTML and TeX. A new invocation can reuse those results. If all files are cached, Myne starts neither Lake nor Lean. A single miss uses one Lean worker (`lake env lean` in a Lake workspace). When several files need analysis, two workers can check them concurrently. Myne assembles the results in document order. In watch and serve mode, one worker stays available for later edits; the second exits after the batch.

Myne keys installed Lean libraries to the toolchain and Git dependencies in Lake’s standard build layout to the revisions in `lake-manifest.json`. It checks local imports and path dependencies by their source and compiled files, once per distinct path per build. Watch mode polls these known files directly. A manifest or toolchain change invalidates analysis; an ordinary edit to a chapter leaves unrelated chapters cached. The worker can reuse its last import environment for the same ordered imports and module visibility, while elaborating each file’s commands separately.

A combined analysis can also satisfy a hover-only or dependencies-only request. If you edit a pinned checkout without changing its revision, or a Lean command reads untracked external data, run with `--no-cache` for fresh results. Build imported modules with Lake as usual.

During analysis, Myne reports cache hits and shows a progress bar for files that still need Lean. After the first file finishes, it estimates the time left from the average time per completed file.

To make `--lean-analysis` the default for a project, set both options in `myne.toml`:

```toml
[web]
leanHover = true
dependencyGraph = "elaborated"
```

#### Latex Support for Web output:

When targeting web output, Myne will convert LaTeX content into HTML that can be rendered in a web browser, however we only support a small subset of LaTeX commands for being web safe
for now:
##### Math 
- `$...$` for inline math (the overwhelming majority of math commands are supported)
- `$$...$$` for display math
##### Text Formatting
- `\textit{...}` for italic text
- `\textbf{...}` for bold text
##### Sections and Paragraphs
- `\part{...}` for parts
- `\chapter{...}` for chapters
- `\section{...}` for sections
- `\subsection{...}` for subsections
- `\subsubsection{...}` for subsubsections
- `\paragraph{...}` for paragraphs
##### Citations
- `\cite{...}` for citations within the text
- `\citet{...}` for textual citations
- `\bibliography{...}` for including a bibliography file and reference list.
The web output keeps every inline citation marker. Margin and mobile reference notes repeat only when the same source is at least 480 CSS pixels away from its last visible note.
##### Footnotes
- `\footnote{...}` for footnotes within the text

Any other commands are ignored when rendering for the web output.


### Real Time Updating

Myne should provide a watch and serve mode that automatically rebuilds and serves the document in real time as changes are made to the source files, for both web and local output.

### Dependency Visualization

Myne includes a declaration dependency visualization. The default `basic` graph matches names in source text; it is fast but approximate, particularly for ambiguous names, notation and tactic-generated references. Use `[web].dependencyGraph = "elaborated"` or `--elaborated-deps` to request Lean's elaborated declaration dependencies instead. The latter requires a compatible Lean toolchain (and Lake dependencies for Lake projects), and errors are reported rather than silently falling back. Neither mode replaces Lean's proof checking.

### Type and Proof State Information

[FUTURE FEATURE, DO NOT IMPLEMENT YET]
Myne should provide the ability to display type and proof state information for Lean4 code within the document, similar to how Lean4's interactive mode shows this information, and how Verso allows. 


## Philosophy

Myne is meant to solve two problems with Verso and blueprint. Blueprint keeps track of Lean4 and Tex content separately and requires manual specification of what lemmas are used by what theorems, which can make it cumbersome to manage documents that interleave Lean4 code and LaTeX content. Verso solves this issue by introducing a `.lean` document format that uses the elaborator to directly write Lean4 content within the document, but it does not handle anything like dependency visualization, and worse, its slow. 

Core principles: 
- Dependency graphs with 256 or more edges use WebGL 2 to draw every curve and arrowhead in batches. Declarations and labels remain SVG links. Choose **Layered sections** to rank declarations by their prerequisites within each section. The outline follows the layers, and lighter arrows connect different sections. **Layered sections (3D)** puts those same diagrams on separate depth planes. Choose **3D orbit** in the Layout menu to separate arrows by depth. Drag to rotate, Shift-drag to pan, and scroll to zoom. Click **Auto-rotate** to orbit continuously and **Pause rotation** to hold the current angle. Manual orbit or pan also pauses rotation. Select a declaration to orbit around it; **Reset layout** restores the starting angle. The layered and section layouts retain node dragging. If WebGL is unavailable or its context is lost, the page draws the full graph in SVG.
- Myne keeps normal builds fast by processing source text directly. Elaborated dependency graphs are available as an explicit, slower mode for projects that need precise declaration references.
- Use Lean's built in documentation system for integrating tex content in lean files. Lean supports 
`/-- doc comments -/` and `/-! module doc comments -/` for documenting Lean files. We can extract these
comments and parse tex content inside of them. 
- Use tex style `$math$` and `$$math$$` for inline and display math within the extracted documentation comments, rather than verso `$[math]` and `$$[math]`.

## Functional Requirements

### Implementation
- Myne is written in a subset of C99 and targets the [Tiny C Compiler (TCC)](https://bellard.org/tcc/) for fast compilation and execution, as Myne is primarily a string processor, it uses [StringZilla](https://github.com/ashvardanian/stringzilla) and parallelism for efficient string manipulation.
- Myne uses makefiles for build automation, allowing for efficient incremental builds and easy integration with the TCC compiler.

### Web Rendering
- Myne should use [KaTeX](https://katex.org/) for rendering and directly include the necessary minified KaTeX CSS and JavaScript in the output directory.
- Myne should extract documentation comments and convert them into HTML, preserving the tex content within `$...$` and `$$...$$` for inline and display math respectively.
- On the web, the doc comment and code after `/-- ... -/` share a styled box. By default, the highlighted code ends at the first blank line. In TeX, `def`, `lemma`, and `theorem` comments become AMS theorem environments and the Lean code is omitted.

- Footnotes should be displayed in the margin for web output, unless the screen is too narrow to accommodate them, in which case they should be displayed inline at the bottom of the content.
- Citations should be displayed in the margin for web output, unless the screen is too narrow to accommodate them, in which case they should be displayed inline at the bottom of the content.

- When rendering tex to web, Myne should use the supported commands, and respect sectioning.
- Sectioning for web should work as follows:
- Anything before the first page-producing heading is rendered on the introduction page.
- By default, `\part{...}`, `\chapter{...}`, and `\section{...}` each start a web page because `pageHeading` defaults to `section`.
- Set `pageHeading = "chapter"` to restore chapter-level page splitting, or select a deeper supported heading for smaller pages.
- Headings below the configured page level render within the current page, beginning at `<h2>` beneath the page title.
- In the root Lean file, the first `#` sets the document title. In an included Lean file, the first `#` becomes its chapter; later `#` headings and `##` headings become sections, and deeper Markdown headings retain that hierarchy in the side navigation.
- Web headings use hierarchical numbers, and definitions, lemmas, and theorems share a counter scoped to the current section.

- Myne supports raw CSS styling for web output, providing some default styles and allowing users to create their own. Myne ships with a set of built-in styles that can be used by specifying their names in the `style` configuration option. Built in styles include:
- `plain` : where theorems, lemmas, and definitions are displayed in a simple round cornered box with a name.
- `verso` : where theorems, lemmas, and definitions are displayed in a simple round cornered box with a name, similar to the style used in the Verso website.
- `hutter` : In the style of Macrus Hutters 2025 book, with definitions in green boxes and theorems and lemmas in red boxes.


### Tex Rendering
- Myne should output valid LaTeX that can be compiled with standard LaTeX engines, preserving all commands and environments used in the source files.

## Myne Project Structure

Myne projects are structured as inclusion (dependency) trees of `.tex` and `.lean` files. Dependencies are made with `\input{...}`, `\bibliography{...}`, and `\includegraphics{}` in tex and lean files. Note that this dependency tree is only enforced for rendering purposes, and not for Lean's module system, which may import files that are outside of this tree.

If the root file is a latex file, it should contain a document class command with a title. If the root file is a lean file, its module doc should contain a top level heading `# ...` that represents the title of the document.


## Annotated Lean declarations

### Lean tag glossary

Use `/-- ... -/` for a single Lean declaration and `/-! ... -/` for a [capture block](#capture-blocks). Put each tag at the start of a line in the comment. Tag names are case-sensitive. The text for `@nl`, `@formula`, and `@proof` can span lines until the next tag or the end of the comment. Put the title on the same line as `@name` or on the next nonblank line. For other tags, put the value on the same line as the tag.

| Tag | What it does | Example |
| --- | --- | --- |
| `@name` | Sets the title readers see for the declaration. | `@name Addition by zero` |
| `@label` | Gives the declaration a stable key for references such as `\cref{thm:add-zero}`. | `@label thm:add-zero` |
| `@nl` | Gives the statement in words. If omitted, Myne uses the comment’s untagged prose. | `@nl Adding zero leaves a natural number unchanged.` |
| `@formula` | Displays a formula below the statement. Myne adds `$$` delimiters if omitted. | `@formula n + 0 = n` |
| `@proof` | Adds a proof in words. Myne keeps the inferred declaration kind, or uses theorem if the kind is unknown. | `@proof This follows from the definition of addition.` |
| `@type` | Overrides the declaration kind in HTML and TeX. Accepts `def`, `lemma`, `theorem`, or `corollary`. | `@type lemma` |
| `@capture` | Marks a `/-! ... -/` module comment as the start of a group. Requires a standalone `--myne:end` line. | `@capture block` |
| `@statementReview` | Records human review of a definition, lemma, theorem, or corollary statement. | `@statementReview pending` |
| `@proofReview` | Records human review of a lemma, theorem, or corollary proof, independently of its statement. | `@proofReview changes-requested` |

Both review tags accept `pending`, `reviewed`, or `changes-requested`. Review badges appear in HTML by default and are omitted from TeX and PDF. See the [human review guide](docs/human-review.md) for the review workflow and publishing options.

See the [annotated declarations example](examples/annotations/main.lean) for a statement, formula, and proof in one comment.

Use `\label{key}` on a numbered heading or inside a declaration, then `\ref{key}` for its number or `\cref{key}` for its type and number in the web view and TeX. Documented Lean declarations can also be referenced by their source names, such as `\ref{TM.Tape.NextInput_wf}`, without `@label`. A captured block accepts the name of any declaration it contains; Myne warns when such a name is referenced because `@label` is more stable for the block. TeX output automatically imports `cleveref` when `\cref` is used.

### Capture blocks

Use a `/-! ... -/` module comment to describe several declarations together. End the group with `--myne:end` on its own line. Myne renders one HTML box and infers its kind from the first declaration unless you set `@type`. Each declaration can keep its own Lean `/-- ... -/` doc comment. These comments appear only in the code view. TeX shows the group description once and omits the code.

With `@capture block`, the group extends to the next standalone `--myne:end`, even across other module comments. Without that tag, Myne pairs the end marker with the nearest preceding `/-! ... -/` since the previous capture. If that comment has no recognized Myne tags, Myne still captures the group and warns with the file and line so you can check for accidental capture of ordinary prose.

To migrate an existing `/--` comment containing `@capture block`, change its opener to `/-!`.

```lean
/-!
@name Doubling
@capture block
@nl
Doubling adds a number to itself.
-/
/-- Add a natural number to itself. -/
def double (n : Nat) := n + n

/-- Unfold the definition of doubling. -/
theorem double_eq_add (n : Nat) : double n = n + n := by rfl
--myne:end
```

### Appendices

Use `--myne:appendix_start NAME` and `--myne:appendix_end` as standalone Lean line comments to move the enclosed material to a named appendix after the main text. In web output, appendices are grouped under an **Appendices** category, with each appendix on its own page beneath it and lettered A, B, and so on; declaration numbering restarts within each appendix. TeX output places `\appendix` in the root document after the main text, then inputs the named appendix sections. Markers must be paired and cannot nest.

### Separate TeX root

Set `texRoot` to use a separate LaTeX document for TeX and PDF
output. Myne follows that document's usual `\input` and `\include` commands.
Import each Lean chapter at the point it belongs, for example `\input{Chapters/Arithmetic.lean}`.
Myne rewrites it to the generated TeX path and adds its theorem and reference
setup to the generated preamble. A local class such as `\documentclass{thesis}`
is resolved relative to the source TeX file first. The document in `root` still controls the web output.
