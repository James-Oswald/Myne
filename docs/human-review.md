# Human review of Lean declarations

Use `@statementReview` on a definition, lemma, theorem, or corollary to record
whether a human has checked its statement. Definitions include Lean `def`,
`abbrev`, `opaque`, `structure`, `class`, and `inductive` declarations. A
definition has one review badge. Lemmas, theorems, and corollaries also accept
`@proofReview` so their statements and proofs can be reviewed independently.
When only one of those two statuses is set, the other reads “Not recorded.”

## Author and reviewer workflow

```lean
/--
@statementReview pending
-/
def double (n : Nat) : Nat := n + n
```

```lean
/--
@name Addition by zero
@statementReview reviewed
@proofReview changes-requested
@nl Adding zero on the right leaves a natural number unchanged.
-/
theorem addZeroExample (n : Nat) : n + 0 = n := Nat.add_zero n
```

Put each applicable tag on its own line, at most once. A human reviewer marks a
component `reviewed` after checking it or `changes-requested` if revisions are
needed. Authors and AI tools should set any component they edit back to
`pending`, and should not change it to `reviewed` on a human's behalf. The tags
on a `/-! ... -/` capture header apply to the first declaration only, even
when `@capture block` is omitted. Myne displays member `/-- ... -/` comments
as code and ignores their review tags. To review declarations independently,
give them separate doc comments outside the capture.

Review status is a source annotation, **not** authenticated approval, a record
of who made an edit, or evidence that Lean accepted the proof. Myne does not
reset or verify status automatically. Use Git review history for attribution
and Lean builds for proof checking.

Badges are visible to generated site readers by default wherever a status is
recorded. Use `showHumanReview = false` under `[web]` to hide the badges without
changing the Lean source. TeX and PDF omit them regardless.
