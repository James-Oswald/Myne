# Myne documentation

Myne builds mathematical documents from Lean 4 and LaTeX files. A Lean
doc comment can supply the statement, formula and proof in words. In HTML,
readers can reveal the Lean source and follow dependencies. In print,
they see the typeset mathematics.

## Write a document

See [Downloads](downloads.md) for Homebrew and Windows instructions.

1. [Build Myne and preview your first document](getting-started.md)
2. [Organize chapters, math, references and appendices](authoring.md)
3. [Document declarations and look up tags](declarations.md#lean-tag-glossary)
4. [Record human review of statements and proofs](human-review.md)

## Build and publish

- [Command-line options and myne.toml](configuration.md)
- [Dependency graphs, tooltips and Lean analysis](analysis.md)
- [Publish HTML and PDF with GitHub Actions](publishing.md)
- [Build, test and maintain Myne](development.md)

## Example projects

The [propositional logic showcase](../examples/showcase) proves soundness
and strong completeness for classical natural deduction. It includes
typeset inference rules, a countermodel construction and Peirce's law.
For a single theorem, see [Ten dots](../examples/triangle/main.lean). For a longer document with
a local class and custom commands, see the [thesis example](../examples/thesis).
