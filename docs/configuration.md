# Command line and configuration

Run `myne` in the directory containing `myne.toml`, or pass a directory
with `-i`. Command-line flags override the manifest for that invocation.
In the repository, use `./bin/myne` in place of `myne`.

## Common commands

```sh
./bin/myne -i examples/showcase -f html --serve
./bin/myne -i examples/showcase -f both --pdf
./bin/myne -i examples/basic -f html --lean-analysis
```

| Option | Effect |
| --- | --- |
| `-i PATH` | Use a project directory or a Lean or TeX root file. |
| `--config FILE` | Read this manifest in place of `myne.toml`. |
| `-f FORMAT` | Generate `html`, `tex` or `both`. |
| `-o DIR` | Change the output directory. Use an absolute path to write outside the project unambiguously. |
| `-s STYLE` | Select `plain`, `verso`, `hutter` or a CSS file. |
| `--pdf` | Run `latexmk` on the TeX root. Requires `tex` or `both`. |
| `--watch` | Rebuild when sources or assets change. |
| `--serve` | Watch, serve HTML on localhost and refresh the browser. Requires `html` or `both`. |
| `--port N` | Prefer this port (1–65535). The default is 8000. |
| `--lean-hover` | Show Lean expressions, inferred types, declaration comments and tactic goals in HTML. |
| `--elaborated-deps` | Use Lean to find dependency edges. |
| `--lean-analysis` | Enable both analysis features in one pass. |
| `--lean-workers N` | Limit concurrent Lean processes to 1 or 2 (default 2). |
| `--no-cache` | Bypass analysis cache reads and writes, including rebuilds. |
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
| `darkModeToggle` | `true` | Show the theme switch. The browser remembers the reader's choice across pages. |
| `showHumanReview` | `true` | Show [review badges](human-review.md) where statuses are recorded. |
| `dependencyGraph` | `"basic"` | Match names in text or use `"elaborated"` for [Lean analysis](analysis.md). |
| `dependencyGraphLabels` | `"name"` | Use `"name"` to prefer `@name` for [node labels](analysis.md#read-a-dependency-graph) or `"lean"` to show Lean names for every node. |
| `leanHover` | `false` | Enable experimental hover information from Lean. |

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
