# Command line and configuration

Run `myne` in the directory containing `myne.toml`, or pass a directory
with `-i`. Command-line flags override the manifest for that invocation.
You can mix short and long flags. Short flags are case-sensitive, so
`-s` selects a style and `-S` starts the preview server. Run `myne -h`
for the full list. In the repository, use `./bin/myne` in place of `myne`.

## Common commands

```sh
./bin/myne -i examples/showcase -f html -S -p 8080
./bin/myne -i examples/showcase -f both -P
./bin/myne -i examples/basic -f html -a1 -j 1
```

| Option | Effect |
| --- | --- |
| `-i PATH` | Use a project directory or a Lean or TeX root file. |
| `-c FILE`, `--config FILE` | Read this manifest in place of `myne.toml`. |
| `-f FORMAT` | Generate `html`, `tex` or `both`. |
| `-o DIR` | Change the output directory. Use an absolute path to write outside the project unambiguously. |
| `-s STYLE` | Select `plain`, `verso`, `hutter` or a CSS file. |
| `-C`, `--collapsible-sidebar` | Enable the collapsible sidebar for this HTML build. |
| `-b`, `--hide-proofs` | Start HTML pages with Lean statements visible and proofs folded to `by ...`. |
| `-P`, `--pdf` | Run `latexmk` on the TeX root. Requires `tex` or `both`. |
| `-w`, `--watch` | Rebuild when sources or assets change. |
| `-S`, `--serve` | Watch, serve HTML on localhost and refresh the browser. Requires `html` or `both`. |
| `-p N`, `--port N` | Prefer this port (1–65535). The default is 8000. |
| `-H`, `--lean-hover` | Show Lean expressions, inferred types, declaration comments and tactic goals in HTML. |
| `-r N`, `--hover-depth N` | Override [hover depth](analysis.md#hover-depth). Use `0` to disable hovers, a positive number to limit tooltip levels or `-1` for full recursion. |
| `-d`, `--elaborated-deps` | Use Lean to find dependency edges. |
| `-aN`, `--lean-analysis=N` | Choose an [analysis level](analysis.md#choose-the-analysis-mode). Use `-a0` for source only, `-a1` for one hover level with Lean dependencies, `-a2` for recursive hovers or `-a3` to include appendices and formula hovers. |
| `-a`, `--lean-analysis` | Same as `-a1`. |
| `-A`, `--full-analysis` | Same as `-a3`. |
| `-j N`, `--lean-workers N` | Limit concurrent Lean processes to 1 or 2 (default 2). |
| `-n`, `--no-cache` | Bypass analysis cache reads and writes, including rebuilds. |
| `-h`, `--help` | Print usage and exit. |

If the preferred port is busy, follow the actual URL printed by Myne.
With `both`, watch and serve run `latexmk` on each build. If compilation
fails, successful HTML can still refresh and the previous successful TeX
and PDF stay available. Use `-f html --serve` to preview without LaTeX.

## Project settings

Here is a manifest for the [showcase](../examples/showcase/myne.toml).
Root, output and stylesheet paths are relative to the manifest directory.

```toml
root = "main.lean"
texRoot = "document.tex"
format = "both"
outputDir = "out"
bibliography = ["references.bib"]

[web]
style = "style.css"
pageHeading = "section"
```

| Key | Meaning |
| --- | --- |
| `root` | First `.lean` or `.tex` file to read. Required unless you pass a root file directly. |
| `texRoot` | Optional [separate TeX root](authoring.md#separate-tex-root) for print. |
| `format` | Defaults to `"html"`. Use `"tex"` for LaTeX sources or `"both"` for both trees. |
| `outputDir` | Defaults to `"out"`. Myne writes into `html/` and `tex/` beneath it. Choose a directory separate from the project root. |
| `bibliography` | One `.bib` path or a single-line array of paths. |

## Web options

Set these under `[web]`.

| Key | Default | Meaning |
| --- | --- | --- |
| `style` | `"plain"` | Choose colored declaration boxes, `"verso"` for a warm paper background, `"hutter"` for green definitions and red results, or a path ending in `.css`. |
| `pageHeading` | `"section"` | Deepest heading to start a page. Choose `part`, `chapter`, `section`, `subsection` or `subsubsection`. |
| `tableOfContents` | `true` | List top-level pages on the title page and immediate children on parent pages. |
| `collapsibleSidebar` | `false` | Group child pages under expandable headings and add a **Contents** button to show or hide the sidebar. |
| `hideProofs` | `false` | Start with [Lean proofs folded](#lean-proof-visibility), like `--hide-proofs`. |
| `darkModeToggle` | `true` | Show the theme switch. The browser remembers the reader's choice across pages. |
| `showHumanReview` | `true` | Show [review badges](human-review.md) where statuses are recorded. |
| `analysisLevel` | unset | Select [level 0, 1, 2 or 3](analysis.md#choose-the-analysis-mode) for the project. When set, this replaces `leanHover` and `dependencyGraph`. A command-line level takes precedence. |
| `dependencyGraph` | `"basic"` | Match names in text or use `"elaborated"` for [Lean analysis](analysis.md). |
| `dependencyGraphLabels` | `"name"` | Use `"name"` to prefer `@name` for [node labels](analysis.md#read-a-dependency-graph) or `"lean"` to show Lean names for every node. |
| `leanHover` | `false` | Run Lean for code hovers and proof states, like `-H`. |
| `appendixHover` | `false` | Include [appendices](analysis.md#appendices) when generating hovers and proof states. This setting alone never starts Lean. |
| `formulaHover` | `false` | Add experimental hovers to rendered LaTeX when Lean code hovers are enabled. This setting alone never starts Lean. |

### Lean proof visibility

Run `myne --hide-proofs` or set `hideProofs = true` under `[web]` to show
statements such as `theorem swapAnd (P Q : Prop) : P ∧ Q → Q ∧ P := by ...`.
This works at every analysis level, including `-a0`. Definitions, instance
implementations and proofs in prose stay visible. TeX and PDF are unchanged.

Use **Show proofs** and **Hide proofs** to switch views without rebuilding.
The browser remembers the choice across sections in the same tab. **Hide
Lean code** hides both statements and proofs. Showing the code again restores
the previous proof setting.

Folding changes the display only. The HTML includes the original proofs,
and Myne still uses them to compute dependencies.

### Collapsible sidebar

To let readers expand chapters and sections independently, add
`collapsibleSidebar = true` under `[web]`. This works with any style and
uses the pages selected by `pageHeading`, even with `tableOfContents = false`.

Select the arrow to expand or collapse a heading, or select its title to
visit the page. The current branch opens automatically. The browser keeps
other open branches and the sidebar scroll position in the same tab. On
narrow screens the sidebar starts closed. Use the button next to the
document title to open it and press Escape to dismiss it.

## Reference options

Set these under `[web.references]`.

| Key | Default | Meaning |
| --- | --- | --- |
| `publicationVenue` | `true` | Use the first available field from `venue`, `journal`, `booktitle` and `publisher`. |
| `editors` | `true` | Include the BibTeX `editor` field. |
| `editorsOnlyWithoutAuthors` | `true` | Use editors as primary contributors when authors are absent. Set to `false` to also show editors for authored works. |
| `etAlAfter` | `2` | Shorten longer author and editor lists with “et al.” in references and textual citations. Must be positive. |

## Custom commands and declarations

```toml
[commandMap]
"\\specialhead{ABSTRACT}" = "\\section{Abstract}"

[declarationMap]
"def∇" = "def"
"inductive∇" = "def"
```

`commandMap` makes literal substitutions for HTML only. It lets you map
commands from a custom document class to supported headings.

`declarationMap` classifies custom Lean syntax for HTML and TeX. Quote each
prefix and map it to `"def"`, `"lemma"` or `"theorem"`. Myne looks past
attributes and modifiers, tries the longest matching configured prefix
before built-in names, and requires whitespace or the end of the declaration
after the prefix.
