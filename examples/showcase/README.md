# Classical propositional logic

[The Lean development](Chapters/Logic.lean) proves soundness and strong
completeness for classical natural deduction. The language has countably many
atoms, falsity, conjunction, disjunction and implication. Negation abbreviates
implication into falsity. Contexts can be infinite.

The proof of soundness follows the last rule of a derivation. For completeness,
a consistent context grows by one literal at each stage. Each formula mentions
only finitely many atoms, so its truth is settled at a finite stage. Applying
this construction to the premises and the negated conclusion gives a
countermodel whenever the conclusion is underivable. The final section uses
completeness to derive Peirce's law.

## Read and check the proofs

From the repository root, run

```sh
make
lean examples/showcase/Chapters/Logic.lean
./bin/myne -i examples/showcase -f html --lean-analysis --serve
```

The proofs use Lean 4 alone, tested with 4.36.0. In the browser, hover over a
tactic to inspect its goals, or follow an arrow in the dependency graph from
a prerequisite to the result that uses it. Omit `--lean-analysis` to preview
without a Lean installation. Run `make showcase-pdf` with TeX Live and
`latexmk` to produce `examples/showcase/out/tex/document.pdf`.

## Notation

| Mathematics | Lean | Meaning |
| --- | --- | --- |
| $p_i, \bot$ | `atom i`, `bot` | An atom and falsity |
| $A \land B, A \lor B$ | `A ⋏ B`, `A ⋎ B` | Conjunction and disjunction |
| $A \to B, \neg A$ | `A ⟶ B`, `∼A` | Implication and negation |
| $\Gamma,A$ | `Γ ▻ A` | Extend a context |
| $v \models A$ | `v ⊩ A` | Truth at a valuation |
| $v \models \Gamma$ | `Models v Γ` | Satisfaction of all premises |
| $\Gamma \vdash A$ | `Γ ⊢ₚ A` | Derivability |
| $\Gamma \models A$ | `Γ ⊨ₚ A` | Semantic consequence |

[main.lean](main.lean) and [document.tex](document.tex) arrange the same
introduction and proofs for web and print. Check the proof file directly
with Lean, since the document roots use Myne's inclusion commands.
