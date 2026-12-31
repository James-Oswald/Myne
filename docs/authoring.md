# Writing a document

## Chapters and sections

Use a module comment for prose and a [doc comment](declarations.md) for
an individual declaration. In a Lean root, the first `#` supplies the title.
For example, the [showcase root](../examples/showcase/main.lean) places
two files in reading order.

```lean
/-!
# Classical Propositional Logic

\input{Chapters/Introduction.lean}
\input{Chapters/Logic.lean}
-/
```

Myne follows `\input` and `\include` across Lean and TeX files. Lean's
`import` statements control which modules Lean can use. You can import a
library without including its source in the book.

In an included Lean file, the first `#` starts a chapter. Subsequent `#`
headings and `##` start sections, `###` starts a subsection and `####`
starts a subsubsection. A TeX root can use `\documentclass`, `\title`,
`\author` and an `abstract` environment for its opening material.

By default, parts, chapters and sections start web pages. Earlier material
appears on the introduction page. Deeper headings appear within the page,
starting at the second heading level. Myne numbers headings hierarchically
and uses a shared declaration counter in each section. Adjust
[`pageHeading`](configuration.md#web-options) to change the page breaks.

## Math and formatting

In web prose, a blank line separates paragraphs. Indenting a wrapped
line keeps it in the same paragraph. Headings, display math and lists
already provide their own spacing. Use `\\` for an explicit line break.

| Purpose | Syntax |
| --- | --- |
| Inline and display math | `$a+b$`, `$$a+b=c$$` |
| Text emphasis | `\emph{emphasis}`, `\textit{italic}`, `\textbf{bold}` |
| Lists | `itemize` or `enumerate` environments with `\item` |
| Headings | `\part`, `\chapter`, `\section`, `\subsection`, `\subsubsection`, `\paragraph` |
| Figure | `\includegraphics{figures/plot.png}` |
| Footnote | `\footnote{An aside.}` |
| Web link in HTML | `[GMP](https://gmplib.org/)` |
| Cross-reference | [`\label`, `\ref` and `\cref`](declarations.md#cross-references) |

KaTeX renders web math. The HTML renderer understands a subset of LaTeX.
It skips unknown commands and their first braced argument. Use a
[command map](configuration.md#custom-commands-and-declarations) when
a custom macro carries content that readers need.

When generating TeX from Lean comments, Myne translates common Unicode
symbols such as Greek letters, arrows, relations, subscripts and superscripts
into LaTeX. It recognizes math in `$...$`, `$$...$$`, `\(...\)` and `\[...\]`.

Keep figures and other publishable assets inside the project. Asset discovery
and the watcher skip `.lake`, `.git` and `vendor`. For print figures, use
a TeX root that loads `graphicx`.

## Citations

Use `\cite{key}` or `\citep{key}` for a citation marker and `\citet{key}`
for a textual citation. Optional notes can specify a page or introduce a
source, as in `\citep[see][p. 12]{key}`. Use [`@ref`](declarations.md#citing-a-source)
to credit the source of a definition, theorem or proof. Supply a BibTeX
file with `\bibliography{references}` or set `bibliography` in the manifest.
See the [basic example](../examples/basic).

Footnotes and citation notes appear in the margin on wide screens and
below the text on narrow ones. Every citation keeps its marker. A repeated
source gets another note after 480 CSS pixels of separation. References
appear inline in single-page documents and on a dedicated page in
multipage documents. [Reference options](configuration.md#reference-options)
control the venue, editors and length of author lists.

## Appendices

Use `--myne:appendix_start NAME` and `--myne:appendix_end` as standalone Lean
line comments to move the enclosed material to a named appendix after the main
text. In web output, appendices are grouped under an **Appendices** category,
with each appendix on its own page beneath it and lettered A, B, and so on.
Declaration numbering restarts within each appendix. TeX output places
`\appendix` in the root document after the main text, then inputs the named
appendix sections. Markers must be paired and cannot nest.

## Separate TeX root

Set `texRoot` to use a separate LaTeX document for TeX and PDF
output. Myne follows that document's usual `\input` and `\include` commands.
Import each Lean chapter at the point it belongs, for example
`\input{Chapters/Logic.lean}`.
Myne rewrites it to the generated TeX path and adds its theorem and reference
setup to the generated preamble. A local class such as `\documentclass{thesis}`
is resolved relative to the source TeX file first. The document in `root`
still controls the web output.
