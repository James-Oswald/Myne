"""End-to-end CLI tests for the human review annotations."""
from pathlib import Path
import tempfile
import unittest

from test_myne import run


class HumanReviewTests(unittest.TestCase):
    def test_independent_statuses_hide_control_and_unchanged_tex(self) -> None:
        source = """/-! # Review -/
/--
@name Addition
@statementReview reviewed
@proofReview changes-requested
@nl Adding zero on the right does not change a natural number.
@proof By the usual additive identity.
-/
theorem plusZero (n : Nat) : n + 0 = n := Nat.add_zero n

/--
@name Identity
@proofReview: pending
-/
lemma idEq (n : Nat) : n = n := rfl

/-- This theorem is intentionally untagged. -/
theorem noTag : True := trivial

/--
@name Successor
@statementReview pending
@nl Add one to a natural number.
-/
def successor (n : Nat) := n + 1
"""
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            config = root / "myne.toml"
            config.write_text('root = "Main.lean"\nformat = "both"\n')
            lean = root / "Main.lean"
            lean.write_text(source)
            completed = run("-i", ".", cwd=root)
            self.assertEqual(completed.returncode, 0, completed.stderr)
            page = root / "out/html/index.html"
            html = page.read_text()
            self.assertIn('data-review-component="statement" data-review-status="reviewed">'
                          'Statement review: Reviewed', html)
            self.assertIn('data-review-component="proof" data-review-status="changes-requested">'
                          'Proof review: Changes requested', html)
            self.assertIn('data-review-component="statement" data-review-status="not-recorded">'
                          'Statement review: Not recorded', html)
            self.assertIn('data-review-component="proof" data-review-status="pending">'
                          'Proof review: Pending', html)
            self.assertIn('data-review-component="statement" data-review-status="pending">'
                          'Statement review: Pending', html)
            self.assertEqual(html.count("class=human-review>"), 3)
            self.assertEqual(html.count('data-review-component="proof"'), 2)
            self.assertNotIn("@statementReview", html)
            self.assertNotIn("@proofReview", html)
            self.assertIn("By the usual additive identity.", html)
            tex_file = root / "out/tex/Main.tex"
            tagged_tex = tex_file.read_bytes()
            self.assertNotIn(b"@proofReview", tagged_tex)
            self.assertNotIn(b"Statement review", tagged_tex)

            config.write_text('root = "Main.lean"\nformat = "both"\n'
                              '[web]\nshowHumanReview = false\n')
            hidden = run("-i", ".", cwd=root)
            self.assertEqual(hidden.returncode, 0, hidden.stderr)
            self.assertNotIn("class=human-review>", page.read_text())
            self.assertEqual(tagged_tex, tex_file.read_bytes())

            lean.write_text("\n".join(line for line in source.split("\n")
                                      if not line.startswith(("@proofReview", "@statementReview"))))
            untagged = run("-i", ".", cwd=root)
            self.assertEqual(untagged.returncode, 0, untagged.stderr)
            self.assertEqual(tagged_tex, tex_file.read_bytes())

    def test_definition_forms_take_statement_reviews(self) -> None:
        declarations = [
            "private abbrev Count := Nat",
            "opaque answer : Nat := 42",
            "structure Box where\n  value : Nat",
            "class Pointed (α : Type) where\n  point : α",
            "inductive Side where\n  | left | right",
        ]
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "myne.toml").write_text('root = "Main.lean"\n')
            (root / "Main.lean").write_text("\n\n".join(
                f"/--\n@statementReview reviewed\n-/\n{decl}" for decl in declarations
            ))
            result = run("-f", "html", cwd=root)
            self.assertEqual(result.returncode, 0, result.stderr)
            page = (root / "out/html/index.html").read_text()
            self.assertEqual(page.count("Statement review: Reviewed"), len(declarations))
            self.assertNotIn("Proof review:", page)

    def test_documented_variants_capture_and_appendix(self) -> None:
        source = """/-! # Review -/
/--
@type corollary
@statementReview pending
-/
theorem corollaryExample : True := trivial

/--
@statementReview reviewed
@capture block
-/
instance demo : Inhabited Bool := ⟨false⟩

theorem further : True := trivial
--myne:end

--myne:appendix_start Supplement
/--
@proofReview reviewed
-/
theorem supplemental : True := trivial
--myne:appendix_end
"""
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "myne.toml").write_text('root = "Main.lean"\n')
            (root / "Main.lean").write_text(source, encoding="utf-8")
            completed = run(cwd=root)
            self.assertEqual(completed.returncode, 0, completed.stderr)
            pages = [p.read_text(encoding="utf-8") for p in (root / "out/html").glob("*.html")]
            self.assertTrue(any('class="lean-block corollary">' in p and
                                "Statement review: Pending" in p for p in pages))
            self.assertTrue(any("corollaryExample" in p and "Proof review: Not recorded" in p
                                for p in pages))
            self.assertTrue(any("demo" in p and "Statement review: Reviewed" in p and
                                "Review applies to the first declaration only." in p for p in pages))
            self.assertTrue(any("supplemental" in p and "Proof review: Reviewed" in p
                                for p in pages))

    def test_rejects_invalid_duplicate_and_inapplicable_annotations(self) -> None:
        cases = [
            ("@statementReview untrusted", "theorem x : True := trivial",
             "@statementReview must be pending, reviewed, or changes-requested"),
            ("@proofReview", "theorem x : True := trivial",
             "@proofReview must be pending, reviewed, or changes-requested"),
            ("@statementReview reviewed\n@statementReview pending",
             "theorem x : True := trivial", "duplicate @statementReview annotation"),
            ("@proofReview reviewed\n@proofReview reviewed",
             "theorem x : True := trivial", "duplicate @proofReview annotation"),
            ("@proofReview pending", "def x : Nat := 0",
             "@proofReview requires a lemma, theorem, or corollary block"),
            ("@statementReview pending", "",
             "@statementReview requires a definition, lemma, theorem, or corollary block"),
        ]
        for tags, decl, reason in cases:
            for target in ("html", "tex"):
                with self.subTest(tags=tags, format=target), tempfile.TemporaryDirectory() as temp:
                    root = Path(temp)
                    (root / "myne.toml").write_text('root = "Main.lean"\n')
                    (root / "Main.lean").write_text(f"/--\n{tags}\n-/\n{decl}\n")
                    result = run("-f", target, cwd=root)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn(f"Main.lean: {reason}", result.stderr)
