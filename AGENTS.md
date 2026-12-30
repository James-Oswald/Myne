# Myne design decisions

## Keep the document close to the proof

- Use ordinary Lean files. Extract prose from `/-! ... -/` and the description
  of a declaration from `/-- ... -/`. Keep statements, explanations and proofs
  together so authors can maintain one source for the web and print.
- Use TeX conventions for math, including `$...$` and `$$...$$`. Respect the
  author's document structure and keep the inclusion tree independent of
  Lean imports.
- Derive dependencies from the declarations. Authors should never have to
  maintain a second list of which lemmas each theorem uses.

## Choose an analysis level for every new feature

Before implementing a feature, ask **What level does this belong at?**
Choose the lowest level where its cost fits the way authors use that build.
Consider both a cold build and the work repeated after an edit. The timing
targets guide design decisions and will vary with the project and machine.

- **Level 0 (`-a0`, default)** keeps writing and live preview immediate.
  Aim for subsecond builds. Read source text directly and never start Lean
  or Lake. The dependency graph uses text matching.
- **Level 1 (`-a1` or `-a`)** supports frequent rebuilds while working on
  proofs. Aim for under ten seconds. Share one Lean pass per file for the
  whole document's dependency graph, main-text proof states and one level
  of hovers.
- **Level 2 (`-a2`)** favors deeper exploration of the main text. Put
  expensive recursive work here, including hovers inside other hovers.
- **Level 3 (`-a3` or `-A`)** favors completeness across the entire document.
  Include recursive appendix hovers, appendix proof states and experimental
  LaTeX formula hovers.

Each level builds on the previous one. Keep expensive work out of lower
levels, including during cache generation. Check that selecting a lower
level actually skips the work and that switching levels reuses compatible
results.

## Keep ordinary builds fast

- Process source text directly. Preserve the C99 subset, TCC compatibility,
  Make-based incremental builds, StringZilla and parallel string processing.
- Keep Lean elaboration opt-in. Support hover information and elaborated
  dependencies separately and together. Share one elaboration per file,
  reuse workers and cache results. `--no-cache` must skip reads and writes.
- Avoid scanning Mathlib on rebuilds. Track pinned revisions separately
  from local imports. Show progress for the files actually sent to Lean.
- When an elaborated name is missing or ambiguous, warn and fall back to
  text matching for that declaration. Keep the other elaborated results.

## Preserve the reading experience

- Ship KaTeX and its assets with the HTML so the document works offline.
  Keep each explanation and its highlighted Lean code in one box. In print,
  use theorem environments, omit the Lean code and preserve LaTeX commands
  and environments for standard LaTeX tools.
- Keep citations and footnotes in the margin when space allows and below
  the text on narrow screens. Switching sections must leave sidebar entries
  in place. Underline hover targets only on interaction.
- Improve graph speed by changing how the graph is drawn. Keep every node,
  label, edge and arrowhead in the selected graph visible. Preserve 2D and
  3D views, section-local layering and the ability to pause rotation.
- Keep live previews responsive to edits. When the preferred port is busy,
  choose an available one and print the actual URL.

## Keep documentation in one place

Keep the root README short, with setup and a small example illustrated by
real output. Write user documentation in Markdown under `docs/`. Build the
GitHub Pages site from that same material and link to a working project.
