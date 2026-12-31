"""Source attributions on annotated Lean declarations."""
from pathlib import Path
import shutil
import tempfile
import unittest

from test_myne import run


class DeclarationReferenceTests(unittest.TestCase):
    def setUp(self) -> None:
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        (self.root / "myne.toml").write_text(
            'root = "Main.lean"\nformat = "both"\nbibliography = ["refs.bib"]\n'
        )
        (self.root / "refs.bib").write_text(
            "@book{Hutter, author={Hutter}, title={First book}, year={2005}}\n"
            "@article{Legg, author={Legg}, title={Second work}, year={2007}}\n"
        )
        self.source = self.root / "Main.lean"
        self.html = self.root / "out/html/index.html"
        self.tex = self.root / "out/tex/Main.tex"

    def test_multiple_sources_and_formatted_attribution(self) -> None:
        self.source.write_text(r"""/-! # Sources -/
/--
@name Reflexivity
@ref Modified \citet{Hutter}, Definition 1.2, Proof from \citet{Legg}
@nl The statement.
@formula n = n
@proof By reflexivity.
-/
theorem result (n : Nat) : n = n := rfl

/-!
A definition.
@ref:
Adapted for $n$ from \emph{both works} \cite{Hutter,Legg}.
-/
def identity (n : Nat) := n
--myne:end
""")
        result = run("-a0", cwd=self.root)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("warning", result.stderr)
        html, tex = self.html.read_text(), self.tex.read_text()
        self.assertNotIn("@ref", html)
        self.assertEqual(html.count("Source."), 2)
        self.assertLess(html.index("By reflexivity."), html.index("Modified"))
        self.assertLess(html.index("A definition."), html.index("Adapted"))
        self.assertIn("Modified Hutter (2005)", html)
        self.assertIn(", Definition 1.2, Proof from Legg (2007)", html)
        self.assertIn('Adapted for <span class=math>$n$</span> from <em>both works</em>', html)
        self.assertEqual(html.count("class=citation "), 3)
        self.assertEqual(html.count("class=reference-note "), 4)
        self.assertIn('<a href="#ref-Hutter">1</a>,<a href="#ref-Legg">2</a>', html)
        self.assertNotIn("@ref", tex)
        self.assertNotIn("Source.", tex)
        self.assertIn(r"\begin{theorem}[{Reflexivity [Modified \citet{Hutter}, Definition 1.2, "
                      r"Proof from \citet{Legg}]}]", tex)
        self.assertIn(r"\begin{definition}[{[Adapted for $n$ from \emph{both works} "
                      r"\cite{Hutter,Legg}.]}]", tex)
        self.assertEqual(tex.count("Modified"), 1)
        self.assertEqual(tex.count("Adapted"), 1)

    @unittest.skipUnless(shutil.which("latexmk"), "latexmk is not installed")
    def test_pdf_heading_with_bracketed_notes_and_comment(self) -> None:
        self.source.write_text(r"""/--
@name Reflexivity
@ref From \citet[see][p. 12]{Hutter} and \citet{Legg} % draft note
@nl Reflexivity holds.
-/
theorem reflExample (n : Nat) : n = n := rfl
""")
        result = run("-f", "tex", "--pdf", cwd=self.root)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue(self.tex.with_suffix(".pdf").is_file())
        aux = self.tex.with_suffix(".aux").read_text()
        self.assertIn(r"\citation{Hutter}", aux)
        self.assertIn(r"\citation{Legg}", aux)

    def test_uncited_ref_warns_once_and_keeps_text(self) -> None:
        self.source.write_text(r"""/--
@nl See \cite{Hutter}.
@ref \emph{Folklore} % \cite{Legg}
@proof See \citet{Legg}.
-/
theorem result : True := trivial

/-- @ref -/
def empty := 0
""")
        for target in ("html", "tex", "both"):
            with self.subTest(target=target):
                result = run("-f", target, cwd=self.root)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stderr.count("warning:"), 2, result.stderr)
                for line in (3, 8):
                    self.assertIn(f"Main.lean:{line}: @ref", result.stderr)
                self.assertIn(r"\cite", result.stderr)
        self.assertIn("<em>Folklore</em>", self.html.read_text())
        self.assertIn(r"\emph{Folklore}", self.tex.read_text())

    def test_latex_citation_variants(self) -> None:
        self.source.write_text(r"""/-- @ref \citep[see][p. 12]{Hutter} -/
def a := 1

/-- @ref \citet*[\emph{Definition 1.2}]{Legg} -/
def b := 2

/-- @ref \custom{\citeauthor{Hutter}} -/
def c := 3
""")
        result = run(cwd=self.root)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("warning", result.stderr)
        html, tex = self.html.read_text(), self.tex.read_text()
        self.assertIn('see <span class=citation id="cite-1">[<a href="#ref-Hutter">1</a>', html)
        self.assertIn("</span>, p. 12", html)
        self.assertIn('Legg (2007) <span class=citation id="cite-2">', html)
        self.assertIn("</span>, <em>Definition 1.2</em>", html)
        self.assertIn(r"\citet*[\emph{Definition 1.2}]{Legg}", tex)
        self.assertIn(r"\custom{\citeauthor{Hutter}}", tex)

    def test_literal_commands_do_not_count_as_citations(self) -> None:
        self.source.write_text(r"""/--
@ref `\cite{Hutter}`, \\citet{Legg}, \nocite{Legg}, \cite{}
@ref \cite{Legg}
-/
def n := 1
""")
        result = run(cwd=self.root)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr.count("warning:"), 1, result.stderr)
        self.assertIn("Main.lean:2: @ref", result.stderr)
        self.assertEqual(self.html.read_text().count("class=citation "), 1)

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_hover_shows_source_without_extra_citation_notes(self) -> None:
        self.source.write_text(r"""/--
@nl A natural number.
@ref From \citet{Legg}
-/
def seed : Nat := 1

/-- Another name for the same number. -/
def copy := seed
""")
        result = run("-a1", cwd=self.root)
        self.assertEqual(result.returncode, 0, result.stderr)
        html = self.html.read_text()
        self.assertIn("<em>Source.</em> From [Legg]", html)
        self.assertEqual(html.count("class=citation "), 1)
        self.assertEqual(html.count("class=reference-note "), 1)
