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

The proofs use Lean 4 alone, tested with 4.36.0. In the browser, select the
arrow after `by` or a tactic to inspect the proof state. Hover over a term
to see the expression, its type and documentation. Omit `--lean-analysis`
to preview without a Lean installation. Run `make showcase-pdf` with TeX
Live and `latexmk` to produce `examples/showcase/out/tex/document.pdf`.

## Notation

Use `open Propositional` to bring the notation into scope. Lean uses
the types on either side of `⊨` to distinguish truth, satisfaction and
semantic consequence.

| Mathematics | Lean | Meaning |
| --- | --- | --- |
| $p_i, \bot$ | `Formula.atom i`, `⊥` | An atom and falsity |
| $A \land B, A \lor B$ | `A ⋏ B`, `A ⋎ B` | Conjunction and disjunction |
| $A \to B, \neg A$ | `A ⟶ B`, `∼A` | Implication and negation |
| $\varnothing$ | `∅` | The empty context |
| $A \in \Gamma$ | `A ∈ Γ` | Membership |
| $\Gamma \subseteq \Delta$ | `Γ ⊆ Δ` | Context inclusion |
| $\Gamma,A$ | `Γ ▻ A` | Extend a context |
| $v \models A$ | `v ⊨ A` | Truth at a valuation |
| $v \models \Gamma$ | `v ⊨ Γ` | Satisfaction of all premises |
| $\Gamma \vdash A$ | `Γ ⊢ A` | Derivability |
| $\Gamma \models A$ | `Γ ⊨ A` | Semantic consequence |
| $\Gamma \nvdash A$ | `Γ ⊬ A` | Underivability |
| $v \not\models A$ | `v ⊭ A` | Falsity at a valuation |

[main.lean](main.lean) and [document.tex](document.tex) arrange the same
introduction and proofs for web and print. Check the proof file directly
with Lean, since the document roots use Myne's inclusion commands.
