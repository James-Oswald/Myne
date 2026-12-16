# <img src="site/myne.svg" width="42" height="42" align="absmiddle" alt=""> Myne

**Myne is a single-source alternative to Verso and Lean Blueprint.** Write
your mathematics in ordinary Lean 4 files and publish an interactive website
and a typeset paper or book from the same source.

[Try the live demo](https://james-oswald.github.io/Myne/) ·
[Read the paper (PDF)](https://james-oswald.github.io/Myne/tex/document.pdf) ·
[Install Myne](https://james-oswald.github.io/Myne/docs/downloads.html)

**Lean code stays Lean code.** Keep your imports, definitions, tactics and
proofs in the files you already edit and check with Lean. Write chapters in
`/-! … -/` comments and explain each theorem in the `/-- … -/` comment
directly above it. Myne derives the dependency graph from your declarations.

- **On the web**, readers can inspect types, expand tactic goals, follow
  definitions and explore the [proof graph](https://james-oswald.github.io/Myne/example/dependencies.html).
- **For print**, Myne generates editable `.tex` files with theorem and proof
  environments, equations, citations and cross-references. The mathematical
  argument appears in the paper and the Lean code stays out of print.
  You can also include Lean chapters in an existing LaTeX document.

## One theorem on the web and in print

Compare [the Lean source](examples/showcase/Chapters/Logic.lean#L611-L620)
with [the interactive corollary](https://james-oswald.github.io/Myne/example/section-006.html#myne-target-37)
and [page 7 of the PDF](https://james-oswald.github.io/Myne/tex/document.pdf#page=7).

```lean
/--
@name Soundness and completeness
@type corollary
@nl A formula is derivable exactly when it holds in every model
of the assumptions.
@formula $$\Gamma \vdash A \quad\Longleftrightarrow\quad \Gamma \models A$$
@proof Combine \cref{thm:soundness} and \cref{thm:completeness}.
-/
theorem adequacy : (Γ ⊢ A) ↔ (Γ ⊨ A) :=
  ⟨soundness, completeness⟩
```

[![Web output showing the corollary, its explanation and the Lean proof](site/adequacy.png)](https://james-oswald.github.io/Myne/example/section-006.html#myne-target-37)

## Build the example

With Git, Make, Python 3.9+ and a C compiler, run

```sh
git clone --recurse-submodules https://github.com/James-Oswald/Myne.git
cd Myne
make
./bin/myne -i examples/showcase -f html --serve
```

Open the address Myne prints. The first build downloads KaTeX. The preview
works without Lean or LaTeX. With Lean installed, add `--lean-analysis` for
interactive hovers, proof states and dependencies computed by Lean.

To generate the LaTeX source, run `./bin/myne -i examples/showcase -f tex`.
With TeX Live and `latexmk` installed, `make showcase-pdf` also compiles
the paper.

[Getting started](docs/getting-started.md) · [Documentation](docs/README.md) · [Example project](examples/showcase)
