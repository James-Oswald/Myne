# Dependency graphs and Lean analysis

## Read a dependency graph

Open **Dependency graph** in the document header to see `dependencies.html`.
Arrows run from prerequisites to results. The graph covers documented
declarations in the book. Myne repeatedly removes definitions with no
dependents, retaining lemmas, theorems and corollaries. Cycles are grouped.

By default, graph nodes show each declaration’s `@name`, falling back to
its Lean name. A [capture block](declarations.md#capture-blocks) with one
named declaration uses the block’s title. If it contains several named
declarations, each keeps its Lean name, even if only one survives pruning.

To label every node with its Lean name, set `dependencyGraphLabels = "lean"`
under `[web]` in `myne.toml` and rebuild the document.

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

Choose how much work Myne does for an HTML build. A plain `myne -S` starts
with level 0 unless the project requests Lean analysis.

| Level | When to use it | Lean features |
| --- | --- | --- |
| `-a0` | Preview edits immediately | Read source text only. The graph matches names in the text. |
| `-a1` or `-a` | Read proofs while editing | Compute dependencies with Lean. Show tactic goals and one level of hovers in the main text. |
| `-a2` | Explore nested types and expressions | Add fully recursive hovers in the main text. |
| `-a3` or `-A` | Include the entire document | Extend recursive hovers and proof states to appendices and enable [formula hovers](#experimental-formula-hovers). |

Level 0 never starts Lean, even if the project enables it. Text matching
can miss references introduced by notation or tactics. A successful text
build says nothing about proof correctness.

Levels 1 through 3 use the same elaborated dependency graph, including
appendices. Myne shares one Lean pass per relevant file between dependencies
and hovers. Recursive hovers can take much longer on large proofs.

For a trusted project with Lean installed, try

```sh
./bin/myne -i examples/basic -f html -a1 --serve
```

Myne uses `lean` for standalone files and `lake env lean` in a Lake project.
Build imported modules with `lake build` first. Lean commands can execute
code. These features apply only to the HTML part of a build.

For experimental distributed prerequisite builds, see [DistriLake prebuild](distrilake.md).
The same Myne analysis levels still apply.

Use `--lean-analysis=N` for the long form. Bare `--lean-analysis` selects
level 1 and `--full-analysis` selects level 3. If you give several levels,
the last one wins. To enable just one feature, use either of these flags.

- `-H` (`--lean-hover`) shows expressions, inferred types and documentation
  when you hover over Lean code and enables expandable proof states.
- `-d` (`--elaborated-deps`) reads constants from elaborated types and proof terms.
  Imported declarations outside the document do not become nodes.
  Lean errors fail the build. If a name is missing or ambiguous after
  elaboration, Myne warns and uses text matching for that declaration,
  skipping ambiguous text matches. Other edges still use Lean's results.

### Hover depth

The analysis level chooses a set of features. Use `-r N` (`--hover-depth N`)
to change only how many levels of tooltips Lean generates. A term in code,
an expanded proof state or a rendered formula opens the first level.

| Command | Result |
| --- | --- |
| `myne -a -r 0` | Keep elaborated dependencies and skip all Lean hovers and proof states. |
| `myne -a` | Show the first tooltip with its expression, type and documentation. |
| `myne -a -r 2` | Allow a second tooltip on terms inside the first tooltip. |
| `myne -a -r -1` | Generate fully recursive tooltips, like `-a2`. |
| `myne -A -r 1` | Include appendices and formula hovers with just one tooltip level. |

Any positive integer sets the maximum number of levels. For example,
`myne -r 2` enables two levels without requesting elaborated dependencies.
The depth setting overrides levels 1 through 3 regardless of flag order.
An explicit `-a0` disables all Lean features, including `-H`, `-d` and `-r`.

### Appendices

At levels 1 and 2, Myne skips hovers and proof states in appendices by
default. Lean still checks appendix files for dependency edges. With `-H`
alone, Myne skips appendix-only files entirely. In a shared file it generates
hovers only for code displayed in the main text. Level 3 includes both.

This applies to [named appendices](authoring.md#appendices), material after
`\appendix`, and headings beginning with “Appendix” or “Appendices”, such as
`\chapter{Appendix A. Machine Constructions}`. A heading covers its subsections
until the next heading at the same or a higher level. To include appendix
hovers, set `appendixHover = true` under `[web]` in `myne.toml`.

### Inspect code and proof states

Select the small arrow after `by` to see the initial goal. The arrow after
each tactic shows the hypotheses and goals remaining after that step.
Select it again to collapse the state. You can leave several lines open
to compare steps. When tactics share a line, their arrows switch between
states below that line. With an arrow focused, press Enter or Space.

Hover over a Lean term or focus it with Tab. This works in the proof
itself and in an expanded proof state, including hypothesis names, their
types, local values and the goal. The underline marks the selected
expression. Hovering over `∧` in `P ∧ Q` underlines the entire
conjunction and shows **Expression** `And P Q` and **Type** `Prop`.
Hovering over `P` selects just `P`.

For an application, Myne shows the qualified name of the outer function
or constructor and keeps Lean's usual notation inside its arguments.
In the [logic example](../examples/showcase/Chapters/Logic.lean), hover
over `⟶` in `(A ⋏ B) ⟶ (B ⋏ A)` to see
`Propositional.Formula.impl (A ⋏ B) (B ⋏ A)`. Hover over the second `⋏`
to see `Propositional.Formula.conj B A`. Both have type `Formula`.

With `-r 3`, hover over terms in a tooltip's **Type** or **Expression**
to open another tooltip. In the proof of `swapConj`, expand the arrow
after `have h`. Hover over `h`, then over `⋏` in its type, then over
`Formula` in the next tooltip. Tab moves into a tooltip, Shift+Tab from
its first item returns to the term, and Escape closes one level at a time.

Long expressions scroll within the tooltip so you can still see their type.
With the term focused, press Tab to enter a scrollable expression and use
the arrow keys to read it. Shift+Tab returns to the term. Myne shortens
expressions and types longer than 8 KiB with an ellipsis. This limit does
not apply to proof states.

**Double-click** a term to jump to its definition, or use **Ctrl-click** on
Windows or Linux and **Command-click** on macOS. With a term focused, use
the same modifier with Enter. The shortcut appears when Lean can locate
the declaration or local variable in the rendered document. Use the
browser's Back button to return to the proof.

The tooltip shows the declaration's own doc comment when available,
including comments from imported modules. Myne renders the title, statement,
math and proof of an [annotated comment](declarations.md). Members of a
[capture block](declarations.md#capture-blocks) inherit the block description
unless they have their own `/-- ... -/` comment. This also applies to structure
fields. A comment above `Q : Type` appears when you hover over `Q` in the
structure or in a projection such as `M.Q`.

The tooltip renders Markdown links to HTTP and HTTPS addresses in Lean
and Mathlib comments. Hover over `Nat` to follow the **GMP** link. Myne also
resolves Lean's `lean-manual://` links using the project's Lean toolchain.
Press Tab to move through the links and on to the next term, or Escape
to close the tooltip.

### Experimental formula hovers

Myne renders LaTeX with KaTeX in every mode. Level 3 (`myne -S -A`) also
enables hovers on rendered formulas. The browser matches formulas using
the same Lean results as code hovers.

To add formula hovers whenever code hovers are enabled, set this in
`myne.toml`.

```toml
[web]
formulaHover = true
```

This setting takes effect with `-H`, `-a1`, `-a2` or `leanHover = true`. It leaves
plain source builds and dependencies-only builds unchanged.

Try this declaration in a Lean file.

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

Myne compares the visible math with Lean expressions in the same
declaration block. Hover over the function name or operator to inspect
the entire application, including its result type. Hover over an argument
to inspect that argument alone. The order and grouping of arguments matter.

| LaTeX | Lean | Hover over |
| --- | --- | --- |
| `R(a,b)` | `R a b` | `R` |
| `R(f(a),b)` | `R (f a) b` | `R` or `f` |
| `Arrow(a,b)` | `a -> b` | `Arrow` |
| `a \to b` | `Arrow a b` | `→` |
| `\Gamma \vdash A \land B` | `Derives Γ (A ⋏ B)` | `⊢` or `∧` |
| `\forall A \in \Gamma, A \in \Delta` | `∀ {A}, A ∈ Γ → A ∈ Δ` | `∀` |
| `\exists x \in S, P(x)` | `∃ x, x ∈ S ∧ P x` | `∃` |

In **Contexts** (Definition 1.3), hover over `∀` to inspect the entire
quantified statement. Each `∈` selects its own membership claim. Myne
recognizes explicit and implicit Lean binders, including `(A : Formula)`,
`{A}` and `⦃A : Formula⦄`. A bounded universal uses an implication in
Lean, while a bounded existential uses a conjunction.

In the [logic example](../examples/showcase/Chapters/Logic.lean),
find **Implication** in **The truth lemma**. Hover over the conclusion's
`D` to see `Propositional.Utils.Agrees Δ v (A ⟶ B)` of type `Prop`.
Hover over the arrow inside the last argument to see
`Propositional.Formula.impl A B` of type `Formula`.

Myne recognizes common logical, set and arithmetic symbols and numeric
subscripts such as `x_1` for `x₁`. It can infer a local abbreviation such
as `D` when the arguments identify a single function. In surrounding prose,
a symbol can refer to a uniquely named declaration on that page.
Conflicting types, renamed variables and custom notation can prevent a
match. Individual arguments may still have hovers. These matches are
reading aids and do not verify that the prose agrees with the Lean statement.

### Project defaults

To make level 1 the default for a project, add this to `myne.toml`.

```toml
[web]
analysisLevel = 1
```

A command-line level overrides `analysisLevel`. For example, run `myne -S -a0`
while writing and `myne -a3` to build the full site. A level sets both code
hovers and the graph mode. Omit it to configure `leanHover` and
`dependencyGraph` independently. At levels 1 and 2 you can opt into
`appendixHover` or `formulaHover` separately.

## Workers and caching

Use `--lean-workers 1` to limit memory or process uncached files in document
order when Lean commands have side effects. The default is two workers.

Myne caches each file’s analysis under `<outputDir>/.myne-analysis/`, outside
the published HTML and TeX. A new invocation can reuse those results. If all
files are cached, Myne starts neither Lake nor Lean. A single miss uses one
Lean worker (`lake env lean` in a Lake workspace). When several files need
analysis, two workers can check them concurrently. With one uncached file,
the worker can generate hovers for two commands concurrently. Use
`-j 1` to serialize both files and hovers. Myne writes the results in
document order.

In watch and serve mode the primary worker keeps Lean snapshots for the
last file it analyzed. When you edit that file, Lean can reuse commands
before the edit. After a change inside a single theorem proof, Myne also
checks later declarations for matching expressions, local contexts and
proof states. It can reuse their tooltips while updating source locations
and links. Dependency edges still come from the current Lean environment.

The first edit after a restart, a file switch or a change to imports can
require a full pass. A build served entirely from disk does not warm the
worker. `--no-cache` disables both disk caching and snapshot reuse.

Myne keys installed Lean libraries to the toolchain and Git dependencies in
Lake’s standard build layout to the revisions in `lake-manifest.json`. It
checks local imports and path dependencies by their source and compiled files,
once per distinct path per build. Watch mode polls these known files directly.
A manifest or toolchain change invalidates analysis. An ordinary edit to a
chapter leaves unrelated chapters cached. The worker can reuse its last import
environment for the same ordered imports and module visibility, while
elaborating each file’s commands separately.

Myne keeps the single-level and recursive results separately, so you can
switch back to level 1 after a full build. Levels 2 and 3 share results for
files entirely in the main text. A combined analysis can also satisfy a
hover-only or dependencies-only request.

If you edit a pinned checkout without changing its revision, or a
Lean command reads untracked external data, run with `--no-cache` for fresh
results. Build imported modules with Lake as usual.

During analysis, Myne reports cache hits and counts only files that still
need Lean. After the first file finishes, it estimates the time left from
the average time per completed file.

With Lean code hovers enabled, Myne reports how many targets it reused
and shows a **Lean hovers** bar for the remaining source terms and proof
steps after elaboration. Some terms have many nested
types and expressions, so the bar can move unevenly. A one-file build
stays at `0/1 files` while this bar advances. Use `-d` (`--elaborated-deps`)
alone for Lean dependencies without generating hover data.
