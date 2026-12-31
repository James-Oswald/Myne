# Annotated Lean declarations

Place a `/-- ... -/` doc comment immediately before a declaration. HTML
shows the comment and highlighted code in one box. The code stops at the
first blank line, another doc comment or an appendix boundary. Use a
[capture block](#capture-blocks) to span blank lines or group declarations.

```lean
/--
@name Adding zero
@label thm:add-zero
@nl Adding zero on the right leaves a natural number unchanged.
@formula n + 0 = n
@proof This follows from the definition of addition.
-/
theorem add_zero_example (n : Nat) : n + 0 = n := Nat.add_zero n
```

TeX places the description in an AMS definition, lemma, theorem or
corollary environment and omits the Lean code. An `instance` uses theorem
styling by default. Use `/-! ... -/` module comments for surrounding prose.

## Lean tag glossary

Put each tag at the start of a line in the comment. Tag names are
case-sensitive. The text for `@nl`, `@formula`, `@proof`, and `@ref` can span
lines until the next tag or the end of the comment. Put the title on the same line
as `@name` or on the next nonblank line. For other tags, put the value on the
same line as the tag.

| Tag | What it does | Example |
| --- | --- | --- |
| `@name` | Sets the title readers see for the declaration. | `@name Addition by zero` |
| `@label` | Gives the declaration a stable key for references such as `\cref{thm:add-zero}`. | `@label thm:add-zero` |
| `@nl` | Gives the statement in words. If omitted, Myne uses the comment’s untagged prose. | `@nl Adding zero leaves a natural number unchanged.` |
| `@formula` | Displays a formula below the statement. Myne adds `$$` delimiters if omitted. | `@formula n + 0 = n` |
| `@proof` | Adds a proof in words. Myne keeps the inferred declaration kind, or uses theorem if the kind is unknown. | `@proof This follows from the definition of addition.` |
| `@ref` | Credits the [source of a declaration](#citing-a-source) or its proof. | `@ref Adapted from \citet{Hutter}, Definition 1.2` |
| `@type` | Overrides the declaration kind in HTML and TeX. Accepts `def`, `lemma`, `theorem`, or `corollary`. | `@type lemma` |
| `@capture` | Starts a [group of declarations](#capture-blocks). Requires a standalone `--myne:end` line. | `@capture block` |
| `@statementReview` | Records human review of a definition, lemma, theorem, or corollary statement. | `@statementReview pending` |
| `@proofReview` | Records human review of a lemma, theorem, or corollary proof, independently of its statement. | `@proofReview changes-requested` |

Both review tags accept `pending`, `reviewed`, or `changes-requested`. Review
badges appear in HTML by default and are omitted from TeX and PDF. See the
[human review guide](human-review.md) for the review workflow and publishing
options.

See the [annotated declarations example](../examples/annotations/main.lean)
for a statement, formula, and proof in one comment.

## Citing a source

Use `@ref` to credit another work. You can cite several works in one note
and explain which parts come from each.

```lean
@name Reflexivity
@ref Modified \citet{Hutter}, Definition 1.2, Proof from \citet{Legg}
```

In print, Myne puts the note in square brackets after the name in the
declaration heading, as in *Theorem 1 (Reflexivity [Modified …])*. Without
`@name`, the heading contains just the bracketed note. In HTML, a *Source*
line follows the statement and any proof.

You can also group keys with `\cite{Hutter,Legg}`. The note accepts arbitrary
LaTeX for print. HTML uses the usual [prose formatting](authoring.md#math-and-formatting)
and [citation links](authoring.md#citations). If a note has no recognized
citation command, Myne warns at the `@ref` line and keeps the text.

## Cross-references

Refer to the example above with `\ref{thm:add-zero}` for its number or
`\cref{thm:add-zero}` for its type and number in both formats. You can also
place `\label{key}` on a numbered heading or inside a declaration. Documented
Lean declarations can also be referenced by their source names, such as
`\ref{TM.Tape.NextInput_wf}`, without `@label`. A captured block accepts the
name of any declaration it contains. Myne warns when such a name is referenced
because `@label` is more stable for the block. TeX output automatically
imports `cleveref` when `\cref` is used.

## Capture blocks

Use a `/-! ... -/` module comment to describe several declarations together.
End the group with `--myne:end` on its own line. Myne renders one HTML box and
infers its kind from the first declaration unless you set `@type`. Each
member inherits the group's formatted description in
[Lean hovers](analysis.md#choose-the-analysis-mode). A local `/-- ... -/`
comment replaces that description for just that member. The comment also
appears in the code view. TeX shows the group description once and omits
the code.

With `@capture block`, the group extends to the next standalone `--myne:end`,
even across other module comments. Without that tag, Myne pairs the end marker
with the nearest preceding `/-! ... -/` since the previous capture. If that
comment has no recognized Myne tags, Myne still captures the group and warns
with the file and line so you can check for accidental capture of ordinary
prose.

Older `/--` comments with an explicit `@capture block` still work. Myne
warns once per file and reports the first affected line. Change the group
opener to `/-!` to silence the warning. Keep `/--` for individual declarations.

```lean
/-!
@name Doubling
@capture block
@nl
Doubling adds a number to itself.
-/
/-- Add a natural number to itself. -/
def double (n : Nat) := n + n

/-- Unfold the definition of doubling. -/
theorem double_eq_add (n : Nat) : double n = n + n := by rfl
--myne:end
```
