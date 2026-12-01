# Human review of Lean declarations

Myne can show the recorded human review status of a theorem's statement and
proof separately. A reviewer may agree with a statement while asking for a
proof revision, or review a proof without confirming that the statement says
what the author intended.

## First release plan

1. **Record** two independent statuses in the attached Lean doc comment:
   `@statementReview` and `@proofReview`. Each accepts `pending`,
   `reviewed`, or `changes-requested`. Reject invalid values, duplicates,
   and use on non-theorem blocks. Existing untagged declarations stay the same.
2. **Display** explicit text labels in tagged HTML headers. An omitted status
   reads “Not recorded” when the other is present. Allow hiding the badges in
   published HTML without removing working annotations. Do not emit tags or
   badges in TeX or PDF.
3. **Verify** the real CLI against independent statuses, documented theorem
   variants, malformed tags, ordinary builds, and TeX output.

A later release can tie reviews to separately computed statement/proof
fingerprints and show review queues. That needs a reliable source boundary
for each component; this release deliberately does not guess it.

## Author and reviewer workflow

```lean
/--
@name Addition by zero
@statementReview reviewed
@proofReview changes-requested
@nl Adding zero on the right leaves a natural number unchanged.
-/
theorem addZeroExample (n : Nat) : n + 0 = n := Nat.add_zero n
```

Use either tag, or both, at most once, on its own line. A human reviewer marks a
component `reviewed` after checking it or `changes-requested` if revisions are
needed. Authors and AI tools should set any component they edit back to
`pending`, and should not change it to `reviewed` on a human's behalf. The tags
apply to the declaration that starts a Myne theorem, lemma, or corollary block,
not to other declarations collected in an `@capture block`.

Review status is a source annotation, **not** authenticated approval, a record
of who made an edit, or evidence that Lean accepted the proof. Myne does not
reset or verify status automatically. Use Git review history for attribution
and Lean builds for proof checking.

Badges are visible to generated site readers by default wherever a status is
recorded. Use `showHumanReview = false` under `[web]` to hide the badges without
changing the Lean source. TeX and PDF omit them regardless.
