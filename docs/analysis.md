# Dependency graphs and Lean analysis

## Read a dependency graph

Open **Dependency graph** in the document header to see `dependencies.html`.
Arrows run from prerequisites to results. The graph covers documented
declarations in the book. Myne repeatedly removes definitions with no
dependents, retaining lemmas, theorems and corollaries. Cycles are grouped.

Hover over a node to see its direct dependencies, name, statement and
formula. Click once to keep the selection. Press Escape or right-click to
clear it. To open the declaration, **double-click** the node or use
**Ctrl-click** on Windows or Linux and **Command-click** on macOS.

- **Layered** orders declarations by dependency depth. **Section panels**
  places each section in a labeled grid.
- **Layered sections** ranks prerequisites within each section. Lighter
  arrows connect sections. **Layered sections (3D)** places those diagrams
  on separate depth planes.
- **3D orbit** separates arrows by depth. Drag to orbit, Shift-drag to pan
  and scroll to zoom. Select a node as the pivot. **Auto-rotate** keeps
  turning until you pause it or drag. **Reset layout** restores the view.

In 2D, drag nodes to rearrange them or drag the background to pan. For
graphs with at least 256 edges, WebGL 2 batches curves and arrowheads.
The labels remain SVG links. The full graph falls back to SVG if WebGL
is unavailable or its context is lost.

## Choose the analysis mode

The default graph matches names in source text. This is fast but can
misidentify dependencies or miss references introduced by notation and
tactics. A successful text build says nothing about proof correctness.

For a trusted project with Lean installed, try

```sh
./bin/myne -i examples/basic -f html --lean-analysis --serve
```

Myne uses `lean` for standalone files and `lake env lean` in a Lake project.
Build imported modules with `lake build` first. Lean commands can execute
code. These features apply only to the HTML part of a build.

- `--lean-hover` enables type and documentation hovers and expandable proof
  states.
- `--elaborated-deps` reads constants from elaborated types and proof terms.
  Imported declarations outside the document do not become nodes.
  Lean errors fail the build. If a name is missing or ambiguous after
  elaboration, Myne warns and uses text matching for that declaration,
  skipping ambiguous text matches. Other edges still use Lean's results.
- `--lean-analysis` enables both features with one Lean pass per relevant
  file, just like combining the two individual flags.

Select the small arrow after `by` to see the initial goal. The arrow after
each tactic shows the hypotheses and goals remaining after that step.
Select it again to collapse the state. You can leave several lines open
to compare steps. When tactics share a line, their arrows switch between
states below that line. With an arrow focused, press Enter or Space.

Hover over a term or focus it with Tab. The underline marks the expression
whose type Lean inferred. For example, hovering over `∧` in `P ∧ Q`
underlines the entire conjunction. Hovering over `P` selects just `P`.

The same controls work in Lean code. **Double-click** a term to jump to its
definition, or use **Ctrl-click** on Windows or Linux and **Command-click**
on macOS. With a term focused, use the same modifier
with Enter. The shortcut appears when Lean can locate the declaration or
local variable in the rendered document. Use the browser's Back button
to return to the proof.

The tooltip shows the declaration's own doc comment when available,
including comments from imported modules. Myne renders the title, statement,
math and proof of an [annotated comment](declarations.md). Members of a
[capture block](declarations.md#capture-blocks) inherit the block description
unless they have their own `/-- ... -/` comment.
Press Tab from the focused term to reach a link or Escape to close the tooltip.

### Experimental formula hovers

With `--lean-hover` or `--lean-analysis`, try this declaration in a Lean file.

```lean
/--
@name Identity
@formula $$A \rightarrow A$$
-/
theorem identityExample (A : Prop) : A -> A := fun a => a
```

Hover over either `A` in the rendered formula to see its Lean type, `Prop`.
Hover over the arrow to underline the whole implication. In a nested
formula such as `$A \to B \to A$`, the second arrow selects just `B → A`.
When the matching Lean term has documentation or a definition link, you
can inspect it or jump to it using the same mouse controls as in the code.

Myne compares the visible math with expressions in the same declaration
block. It recognizes common logical, set and arithmetic symbols, simple
applications such as `f(x)`, and numeric subscripts such as `x_1` for `x₁`.
In surrounding prose, a symbol can refer to a uniquely named declaration
on that page. Unrecognized expressions can still have hoverable parts.
Conflicting types, renamed variables and custom notation can prevent a
match. These hints do not check that the prose and Lean statement agree.

### Project defaults

To make `--lean-analysis` the default for a project, set both options in
`myne.toml` as follows.

```toml
[web]
leanHover = true
dependencyGraph = "elaborated"
```

## Workers and caching

Use `--lean-workers 1` to limit memory or process uncached files in document
order when Lean commands have side effects. The default is two workers.

Myne caches each file’s analysis under `<outputDir>/.myne-analysis/`, outside
the published HTML and TeX. A new invocation can reuse those results. If all
files are cached, Myne starts neither Lake nor Lean. A single miss uses one
Lean worker (`lake env lean` in a Lake workspace). When several files need
analysis, two workers can check them concurrently. Myne assembles the results
in document order. In watch and serve mode, one worker stays available for
later edits. The second exits after the batch.

Myne keys installed Lean libraries to the toolchain and Git dependencies in
Lake’s standard build layout to the revisions in `lake-manifest.json`. It
checks local imports and path dependencies by their source and compiled files,
once per distinct path per build. Watch mode polls these known files directly.
A manifest or toolchain change invalidates analysis. An ordinary edit to a
chapter leaves unrelated chapters cached. The worker can reuse its last import
environment for the same ordered imports and module visibility, while
elaborating each file’s commands separately.

A combined analysis can also satisfy a hover-only or dependencies-only
request. If you edit a pinned checkout without changing its revision, or a
Lean command reads untracked external data, run with `--no-cache` for fresh
results. Build imported modules with Lake as usual.

During analysis, Myne reports cache hits and shows a progress bar for files
that still need Lean. After the first file finishes, it estimates the time
left from the average time per completed file.
