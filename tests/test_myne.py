"""End-to-end checks for Myne's examples and mixed-source behavior."""
from __future__ import annotations

from html import unescape
from html.parser import HTMLParser
import http.client
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import tempfile
import time
import unittest

REPO = Path(__file__).resolve().parents[1]
MYNE = REPO / "bin" / ("myne.exe" if os.name == "nt" else "myne")


def run(*args: str, cwd: Path) -> subprocess.CompletedProcess[str]:
    return subprocess.run([str(MYNE), *args], cwd=cwd, capture_output=True, text=True)


class MyneTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which("node"), "Node.js is required")
    def test_math_hovers_follow_lean_expression_ranges(self) -> None:
        subprocess.run(["node", str(REPO / "tests/math-hover.cjs")], check=True)

    def test_lean_keyword_highlighting(self) -> None:
        source = """private abbrev Count := Nat
noncomputable opaque value : Count
class Box (α : Type) where
  get : α
def keep : Count → Count := λx => x
theorem same : ∀x : Count, keep x = x := by
  intro x
  exact rfl
#check keep
def abbrev' := "abbrev" -- private abbrev
def «abbrev by» := r#"abbrev"#
/- abbrev /- by -/ class -/
def Example.abbrev := 3
example (abbreviation abbrev₁ αabbrev abbrev? abbrev! : Count) : Count :=
  abbreviation + abbrev₁ + αabbrev + abbrev? + abbrev! + Example.abbrev"""
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "main.lean").write_text(f"/-! @name Keywords -/\n{source}\n--myne:end\n")
            result = run("-i", "main.lean", "-f", "html", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            page = (base / "out/html/index.html").read_text()
            code = page.split('<pre class="lean-code"><code>')[1].split("</code>")[0]
            self.assertEqual(unescape(re.sub(r"<[^>]*>", "", code)).strip(), source)
            self.assertEqual(re.findall(r"<span class=kw>([^<]+)</span>", code), [
                "private", "abbrev", "noncomputable", "opaque", "class", "Type", "where",
                "def", "λ", "theorem", "∀", "by", "intro", "exact", "rfl", "#check",
                "def", "def", "def", "example",
            ])
            self.assertIn('<span class=str>&quot;abbrev&quot;</span>', code)
            self.assertIn('<span class=comment>-- private abbrev</span>', code)

    def test_formula_hover_setting_does_not_request_lean_analysis(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            config = base / "myne.toml"
            (base / "Main.lean").write_text(
                "/-- @formula $$A$$ -/\ntheorem exampleA (A : Prop) : A := missingProof\n"
            )
            config.write_text('root = "Main.lean"\n[web]\nformulaHover = true\n')
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = (base / "out/html/index.html").read_text()
            self.assertIn("$$A$$", html)
            self.assertNotIn("data-lean-type", html)
            self.assertNotIn("function myneMathHovers", (base / "out/html/runtime.js").read_text())

            config.write_text('root = "Main.lean"\n[web]\nformulaHover = "sometimes"\n')
            result = run(cwd=base)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("formulaHover must be true or false", result.stderr)

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_derivability_pointer_targets(self) -> None:
        browser = shutil.which("google-chrome") or shutil.which("chromium")
        if not browser:
            self.skipTest("Chrome or Chromium is required for browser hit testing")
        with tempfile.TemporaryDirectory() as temp:
            out = Path(temp)
            result = run("-o", temp, "-f", "html", "-A", cwd=REPO / "examples/showcase")
            self.assertEqual(result.returncode, 0, result.stderr)
            page = out / "html/section-002.html"
            check = (REPO / "tests/derivability.js").read_text(encoding="utf-8")
            html = page.read_text(encoding="utf-8")
            page.write_text(html.replace("</body>", f"<script>{check}</script></body>"), encoding="utf-8")
            rendered = subprocess.run([
                browser, "--headless", "--no-first-run", "--disable-background-networking",
                "--window-size=1440,960", f"--user-data-dir={out / 'profile'}",
                "--dump-dom", page.as_uri(),
            ], capture_output=True, text=True, timeout=30)
            self.assertEqual(rendered.returncode, 0, rendered.stderr)
            self.assertIn("derivability: ok", rendered.stdout[-500:])

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_lean_analysis_progress_counts_only_analyzed_files(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.tex"\n')
            (base / "main.tex").write_text("\\input{A.lean}\n\\input{B.lean}\n")
            for name in ("A", "B", "Unused"):
                (base / f"{name}.lean").write_text(
                    f"/-- Proof {name}. -/\ntheorem proof{name} : True := by trivial\n"
                )

            result = run("--lean-analysis", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            lines = [line for line in result.stderr.splitlines() if "Lean analysis [" in line]
            self.assertEqual(len(lines), 3, result.stderr)
            self.assertIn("0/2 files (0%): A.lean", lines[0])
            self.assertRegex(lines[1], r"1/2 files \(50%\), ~\d+s left: [AB]\.lean")
            self.assertIn("2/2 files (100%)", lines[2])
            self.assertNotIn("\x1b", result.stderr)
            self.assertNotIn("MYNE_HOVERS", result.stderr)
            self.assertNotIn("Unused.lean", result.stderr)
            for name in ("A", "B"):
                updates = re.findall(
                    rf"Lean hovers \[[#.]+\] (\d+)/(\d+) targets \((\d+)%\): {name}\.lean",
                    result.stderr,
                )
                self.assertGreaterEqual(len(updates), 2, result.stderr)
                total = updates[0][1]
                self.assertEqual(updates[0], ("0", total, "0"))
                self.assertEqual(updates[-1], (total, total, "100"))
                self.assertGreater(int(total), 0)

            cached = run("-a", cwd=base)
            self.assertEqual(cached.returncode, 0, cached.stderr)
            self.assertIn("reused Lean analysis for 2/2 files", cached.stderr)
            self.assertNotIn("Lean hovers [", cached.stderr)
            deps = run("-d", "-n", cwd=base)
            self.assertEqual(deps.returncode, 0, deps.stderr)
            self.assertIn("2/2 files (100%)", deps.stderr)
            self.assertNotIn("Lean hovers [", deps.stderr)

    def test_appendix_only_hover_build_skips_lean(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            config = base / "myne.toml"
            manifest = 'root = "Main.lean"\n[web]\n'
            (base / "Main.lean").write_text(
                "--myne:appendix_start Details\n"
                "/-- Example. -/\ntheorem extra : True := missingProof\n"
                "--myne:appendix_end\n"
            )
            for settings, flags in [("", ["-H"]), ("appendixHover = true", [])]:
                config.write_text(manifest + settings)
                result = run(*flags, cwd=base)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertNotIn("Lean analysis", result.stderr)
                self.assertFalse((base / "out/.myne-analysis").exists())
            config.write_text(manifest + 'appendixHover = "sometimes"\n')
            self.assertIn("appendixHover must be true or false", run(cwd=base).stderr)

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_appendix_files_use_dependency_analysis_without_hovers(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "book.tex"\n')
            (base / "book.tex").write_text(
                "\\chapter{Appendix A. Constructions}\n\\input{Machines.lean}\n"
                "\\chapter{Results}\n% \\appendix\n\\input{Main.lean}\n"
                "\\appendix\n\\chapter{Proofs}\n\\input{Proofs.lean}\n"
            )
            for name in ("Machines", "Main", "Proofs"):
                (base / f"{name}.lean").write_text(
                    f"/-! \\section{{{name}}} -/\n"
                    f"/-- A result. -/\ntheorem proof{name} : True := by trivial\n"
                )
            html = base / "out/html"
            result = run("-a", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("3/3 files (100%)", result.stderr)
            self.assertNotIn("cannot resolve", result.stderr)
            graph = (html / "dependencies.html").read_text()
            sections = sorted(html.glob("section-*.html"))
            self.assertEqual(len(sections), 3)
            for path, name in zip(sections, ("Machines", "Main", "Proofs")):
                page = path.read_text()
                self.assertIn(f"proof{name}", graph)
                self.assertIn(f"proof{name}", page)
                self.assertEqual("data-lean-type" in page, name == "Main")
                self.assertEqual("data-lean-goals" in page, name == "Main")
                self.assertEqual(bool(re.search(rf"Lean hovers .*: {name}\.lean", result.stderr)),
                                 name == "Main")

            for flag, hits in (("-a2", 2), ("-a3", 1), ("-a2", 3)):
                result = run(flag, cwd=base)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn(f"reused Lean analysis for {hits}/3 files", result.stderr)
                for i, path in enumerate(sections):
                    self.assertEqual("data-lean-goals" in path.read_text(), i == 1 or flag == "-a3")

            result = run("-H", "-n", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("0/1 files (0%): Main.lean", result.stderr)
            self.assertNotIn("Machines.lean", result.stderr)
            self.assertNotIn("Proofs.lean", result.stderr)

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_appendix_hover_ranges_and_cache_in_a_mixed_file(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            config = base / "myne.toml"
            manifest = 'root = "Main.lean"\n[web]\n'
            config.write_text(manifest)
            source = (
                "/-- Main result. -/\ntheorem first (α : Prop) (h : α) : α := by exact h\n"
                "--myne:appendix_start Details\n"
                "/-- Supplement. -/\ntheorem extra : True := by exact first True trivial\n"
                "--myne:appendix_end\n"
                "/-- Back in the text. -/\ntheorem last : True := by exact extra\n"
            )
            (base / "Main.lean").write_bytes(source.replace("\n", "\r\n").encode())
            html = base / "out/html"

            def build(*flags):
                result = run(*flags, cwd=base)
                self.assertEqual(result.returncode, 0, result.stderr)
                main = (html / "index.html").read_text()
                blocks = re.findall(r'<pre class="lean-code">(.*?)</pre>', main, re.S)
                self.assertEqual(len(blocks), 2)
                for block in blocks:
                    self.assertIn("data-lean-goals", block)
                appendix = (html / "section-002.html").read_text()
                self.assertIn("extra", appendix)
                link = re.search(r'data-lean-def="section-002.html#([^"]+)"[^>]*>extra</span>', main)
                self.assertIsNotNone(link)
                self.assertIn(f'id="{link[1]}"', appendix)
                return result.stderr, appendix

            log, appendix = build("-a")
            self.assertNotIn("data-lean-", appendix)
            graph = (html / "dependencies.html").read_text()
            self.assertIn('data-from="0" data-to="2"', graph)
            self.assertIn('data-from="2" data-to="1"', graph)
            cached, appendix = build("-a1")
            self.assertIn("reused Lean analysis for 1/1 files", cached)
            self.assertNotIn("data-lean-", appendix)

            config.write_text(manifest + "appendixHover = true\n")
            full, appendix = build("-a")
            self.assertIn("data-lean-goals", appendix)

            def targets(output):
                return int(re.search(r"0/(\d+) targets", output)[1])

            self.assertLess(targets(log), targets(full))
            config.write_text(manifest)
            _, appendix = build("-a")
            self.assertNotIn("data-lean-", appendix)

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_analysis_levels_in_a_file_with_an_appendix(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            manifest = base / "myne.toml"
            manifest.write_text('root = "Main.lean"\n[web]\nanalysisLevel = 3\n')
            (base / "Main.lean").write_text(
                "/-- @formula $$P \\land P$$ -/\n"
                "theorem pair (P : Prop) (p : P) : And P P := by exact ⟨p, p⟩\n"
                "--myne:appendix_start Details\n"
                "/-- A corollary. -/\n"
                "theorem extra (P : Prop) (p : P) : P ∧ P := by exact pair P p\n"
                "--myne:appendix_end\n"
            )
            html = base / "out/html"

            def build(level, *flags, cached=False):
                result = run(*flags, cwd=base)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual("reused Lean analysis for 1/1 files" in result.stderr, cached)
                main = (html / "index.html").read_text()
                appendix = (html / "section-002.html").read_text()
                graph = (html / "dependencies.html").read_text()
                self.assertIn("This graph uses Lean's elaborated types", graph)
                self.assertIn('data-from="0" data-to="1"', graph)
                self.assertIn("data-lean-goals", main)
                self.assertEqual("data-lean-type-hints" in main, level >= 2)
                self.assertEqual("data-lean-apps" in main, level == 3)
                self.assertEqual("data-lean-goals" in appendix, level == 3)
                self.assertEqual("data-lean-type-hints" in appendix, level == 3)
                return main, appendix, graph

            single = build(1, "-a")
            recursive = build(2, "-a2")
            full = build(3, "-a3")
            self.assertEqual(single, build(1, "-a1", cached=True))
            self.assertEqual(recursive, build(2, "--lean-analysis=2", cached=True))
            for flags in ((), ("-A",), ("--full-analysis",), ("--lean-analysis", "3")):
                self.assertEqual(full, build(3, *flags, cached=True))

    def test_hover_depth_validation_and_zero_override(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "Main.lean"\n[web]\nleanHover = true\n')
            (base / "Main.lean").write_text("/-- Draft. -/\ntheorem draft : True := missingProof\n")
            for value in ("-2", "2.5", "1x", "", "999999999999999999999999999"):
                result = run("--hover-depth", value, cwd=base)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("--hover-depth must be", result.stderr)
            result = run("-r", "0", "-H", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertNotIn("Lean analysis", result.stderr)
            self.assertNotIn("data-lean-", (base / "out/html/index.html").read_text())

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_recursive_hover_reuses_polymorphic_projections(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "Main.lean").write_text(
                "structure Model (σ V : Type) where\n  domain : Type\n"
                "class Eval (σ V : Type) (α : Type u) where\n"
                "  Result : Model σ V → Type\n  eval (I : Model σ V) : α → Result I\n"
                "/-- Apply the evaluation. -/\n"
                "def current {σ V : Type} {α : Type u} (I : Model σ V) [h : Eval σ V α] "
                "(a : α) : h.Result I := h.eval I a\n"
                "/-- Unfolding current. -/\n"
                "theorem unfolds {σ V : Type} {α : Type u} (I : Model σ V) [h : Eval σ V α] "
                "(a : α) : current I a = h.eval I a := by\n  simp only [current]\n"
            )
            result = run("-r", "-1", "-i", "Main.lean", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("Lean hovers [", result.stderr)
            html = (base / "out/html/index.html").read_text()
            self.assertIn("data-lean-goals", html)
            self.assertIn("data-lean-type-hints", html)
            # Unresolved universe levels in the simp argument used to expand
            # the same projection recursively, creating 200 copies of self.
            copies = html.count('data-lean-expr="self"')
            self.assertGreater(copies, 0)
            self.assertLess(copies, 100)

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_lean_hover_opt_in_unicode_crlf_and_tactic_goals(self) -> None:
        class HintParser(HTMLParser):
            def __init__(self) -> None:
                super().__init__()
                self.stack: list[tuple[str, int | None]] = []
                self.hints: list[tuple[dict[str, str | None], str]] = []
                self.steps: list[tuple[str, str]] = []
                self.applications = []
                self.values = {}
                self.code = ""

            def handle_starttag(self, tag, attrs):
                attrs = dict(attrs)
                if tag == "code":
                    self.code = ""
                    if "data-lean-apps" in attrs:
                        file, *ranges = map(int, attrs["data-lean-apps"].split())
                        for i in range(0, len(ranges), 3):
                            start, end, value = ranges[i:i + 3]
                            self.applications.append((start, end, f"lean-value-{file}-{value}"))
                if tag == "template" and "id" in attrs:
                    self.values[attrs["id"]] = attrs
                if tag == "button" and attrs.get("class") == "lean-step":
                    self.steps.append((self.code.splitlines()[-1], attrs["data-lean-goals"]))
                if tag != "span":
                    return
                index = None
                if attrs.get("class") == "lean-hint":
                    index = len(self.hints)
                    self.hints.append((attrs, ""))
                self.stack.append((tag, index))

            def handle_endtag(self, tag):
                if tag == "span" and self.stack:
                    self.stack.pop()

            def handle_data(self, data):
                self.code += data
                for _, index in self.stack:
                    if index is not None:
                        attrs, text = self.hints[index]
                        self.hints[index] = attrs, text + data

        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            config = base / "myne.toml"
            config.write_text('root = "Main.lean"\nformat = "both"\n')
            large_atom = "𝛼" * 2200
            source = (
                "/-! # Hover α -/\n"
                "/-- A proof with several steps. -/\n"
                "theorem keep (α : Prop) (a : α) : α ∧ α := by\n"
                "  constructor\n"
                "  · exact id a\n"
                "  · exact a\n"
                "/-- A dependency on keep. -/\n"
                "theorem next (a : True) : True ∧ True := keep True a\n"
                "/-- Inline steps with a comment. -/\n"
                "theorem inlineSteps : True → True → True := by\n"
                "  intro a b; exact a -- done\n"
                "/-!\n@capture block\n@name Formulas\n@nl A shared grammar.\n-/\n"
                "inductive Formula where\n"
                "  | and : Formula → Formula → Formula\n"
                "  | atom : String → Formula\n"
                "open Formula\ninfixr:55 \" ⋏ \" => Formula.and\n--myne:end\n"
                "/-- A nested formula. -/\n"
                'def nested (A B : Formula) := (B ⋏ A) ⋏ atom "x < y & z"\n'
                "/-- A term longer than the hover field limit. -/\n"
                f'def large (A : Formula) := A ⋏\n  atom "{large_atom}"\n'
                "/-- The constructor and its application share a source range. -/\n"
                "def paired (A B : Formula) : Formula × Formula := ⟨A ⋏ B, B ⋏ A⟩\n"
                "/-- @formula $$R(f(x),y)$$ -/\n"
                "def relation (R : Nat → Nat → Prop) (f : Nat → Nat) (x y : Nat) :=\n"
                "  R (f x)\n    y\n"
                '#eval IO.FS.withFile "passes.log" .append fun f => f.putStrLn "Main"\n'
            )
            (base / "Main.lean").write_bytes(source.replace("\n", "\r\n").encode("utf-8"))

            default = run(cwd=base)
            self.assertEqual(default.returncode, 0, default.stderr)
            page = base / "out/html/index.html"
            self.assertNotIn("data-lean-type", page.read_text(encoding="utf-8"))
            self.assertNotIn("data-lean-apps", page.read_text(encoding="utf-8"))
            self.assertNotIn("data-lean-expr", page.read_text(encoding="utf-8"))
            self.assertNotIn("data-lean-goals", page.read_text(encoding="utf-8"))
            default_tex = (base / "out/tex/Main.tex").read_bytes()

            passes = base / "passes.log"
            self.assertFalse(passes.exists())
            for flags in (("--lean-analysis",), ("--lean-hover", "--elaborated-deps"),
                          ("-A", "-r", "1"), ("-a",), ("-H", "-d"), ("--full-analysis", "-r", "1")):
                with self.subTest(flags=flags):
                    result = run(*flags, cwd=base)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    if flags == ("--lean-analysis",):
                        self.assertEqual(passes.read_text().splitlines(), ["Main"])
                        passes.unlink()
                    else:
                        self.assertFalse(passes.exists(), "the equivalent flags should reuse the cache")
                        self.assertIn("reused Lean analysis for 1/1 files", result.stderr)
                    html = page.read_text(encoding="utf-8")
                    self.assertIn("data-lean-goals", html)
                    self.assertIn("data-lean-type", html)
                    formulas = flags[0] in ("-A", "--full-analysis")
                    runtime = (page.parent / "runtime.js").read_text(encoding="utf-8")
                    self.assertEqual("data-lean-apps" in html, formulas)
                    self.assertEqual("function myneMathHovers" in runtime, formulas)
                    graph = (base / "out/html/dependencies.html").read_text(encoding="utf-8")
                    self.assertIn("This graph uses Lean's elaborated types", graph)
                    self.assertIn('<path class=dependency-edge data-from=', graph)
            self.assertEqual(default_tex, (base / "out/tex/Main.tex").read_bytes())
            document = HintParser()
            document.feed(page.read_text(encoding="utf-8"))
            self.assertTrue(document.hints)
            self.assertTrue(all(text.strip() and attrs["tabindex"] == "0"
                                for attrs, text in document.hints))
            self.assertTrue(any(text.strip() == "α" and attrs.get("data-lean-type") == "Prop"
                                for attrs, text in document.hints))
            self.assertTrue(any(text.strip() == "a" and attrs.get("data-lean-type") == "α"
                                for attrs, text in document.hints))
            self.assertTrue(all("data-lean-goals" not in attrs for attrs, _ in document.hints))
            self.assertEqual([line for line, _ in document.steps], [
                "theorem keep (α : Prop) (a : α) : α ∧ α := by",
                "  constructor", "  · exact id a", "  · exact a",
                "theorem inlineSteps : True → True → True := by",
                "  intro a b", "  intro a b; exact a",
            ])
            goals = [state for _, state in document.steps]
            self.assertIn("⊢ α ∧ α", goals[0])
            self.assertEqual(goals[1].count("⊢ α"), 2)
            self.assertEqual(goals[2].count("⊢ α"), 1)
            self.assertIn("case right", goals[2])
            self.assertEqual(goals[3], "no goals")
            self.assertIn("⊢ True", goals[5])
            self.assertEqual(goals[6], "no goals")
            raw = (base / "Main.lean").read_bytes()
            apps = {raw[start:end].decode(): document.values[value]
                    for start, end, value in document.applications}
            relation = apps["R (f x)\r\n    y"]
            self.assertEqual(relation["data-lean-expr"], "R (f x) y")
            self.assertEqual(relation["data-lean-type"], "Prop")
            self.assertNotIn("data-lean-expr-hints", relation)
            self.assertEqual(apps["f x"]["data-lean-type"], "Nat")
            self.assertNotIn("id a", apps)
            runtime = (page.parent / "runtime.js").read_text(encoding="utf-8")
            self.assertTrue(runtime.startswith((REPO / "assets/math-hover.js").read_text(encoding="utf-8")))
            conjunctions = []
            for attrs, text in document.hints:
                if text.strip() == "∧":
                    start, end = map(int, attrs["data-lean-range"].split())
                    conjunctions.append(raw[start:end].decode())
            self.assertEqual(conjunctions, ["α ∧ α", "True ∧ True"])
            self.assertEqual([attrs["data-lean-expr"] for attrs, text in document.hints
                              if text.strip() == "∧"], ["And α α", "And True True"])
            # The operators share documentation and a jump target, but only
            # the outermost notation of each selected expression expands.
            constructor = next(attrs for attrs, text in document.hints if text == "and")
            operators = [attrs for attrs, text in document.hints if text.strip() == "⋏"]
            self.assertEqual([attrs["data-lean-expr"] for attrs in operators[:2]], [
                "Formula.and B A", 'Formula.and (B ⋏ A) (atom "x < y & z")',
            ])
            large = operators[2]["data-lean-expr"]
            start, end = map(int, operators[2]["data-lean-range"].split())
            self.assertEqual(raw[start:end].decode(), f'A ⋏\r\n  atom "{large_atom}"')
            self.assertTrue(large.startswith("Formula.and A"))
            self.assertTrue(large.endswith("𝛼…"))
            self.assertLessEqual(len(large.encode()), 8192)
            for attrs in operators:
                self.assertEqual(attrs["data-lean-type"], "Formula")
                self.assertEqual(attrs["data-lean-doc"], constructor["data-lean-doc"])
                self.assertEqual(attrs["data-lean-def"], "index.html#" + constructor["id"])
            pair = next(attrs for attrs, text in document.hints if text.strip() == "⟨")
            self.assertEqual(pair["data-lean-expr"], "Prod.mk (A ⋏ B) (B ⋏ A)")
            self.assertEqual(pair["data-lean-type"], "Formula × Formula")
            # Even with CRLF and multibyte characters, each local use jumps
            # to its own parameter and the theorem use to its declaration.
            for name in ("keep", "α", "a"):
                hits = [attrs for attrs, text in document.hints if text.strip() == name]
                self.assertIn("id", hits[0])
                self.assertEqual(hits[1]["data-lean-def"], "index.html#" + hits[0]["id"])
            self.assertTrue(all("data-lean-def" not in attrs for attrs, text in document.hints
                                if text.strip() in ("id", "True", "∧")))

            config.write_text('root = "Main.lean"\n[web]\nleanHover = true\nformulaHover = false\n')
            configured = run(cwd=base)
            self.assertEqual(configured.returncode, 0, configured.stderr)
            self.assertIn("data-lean-goals", page.read_text(encoding="utf-8"))
            self.assertNotIn("data-lean-apps", page.read_text(encoding="utf-8"))
            self.assertNotIn("function myneMathHovers", (page.parent / "runtime.js").read_text())
            config.write_text('root = "Main.lean"\n[web]\nformulaHover = true\n')
            configured = run("-H", cwd=base)
            self.assertEqual(configured.returncode, 0, configured.stderr)
            self.assertIn("data-lean-apps", page.read_text(encoding="utf-8"))
            self.assertIn("function myneMathHovers", (page.parent / "runtime.js").read_text())
            self.assertFalse(passes.exists())

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_proof_state_terms_and_nested_types(self) -> None:
        class Hovers(HTMLParser):
            def __init__(self):
                super().__init__()
                self.steps = []
                self.values = {}
                self.binders = {}

            def handle_starttag(self, tag, attrs):
                data = dict(attrs)
                if tag == "button" and data.get("class") == "lean-step":
                    self.steps.append(data)
                if tag == "template" and data.get("id", "").startswith("lean-value-"):
                    self.values[data["id"]] = data
                if data.get("class") == "lean-hint" and "id" in data:
                    self.binders[data["data-lean-expr"]] = data

            def terms(self, data, field):
                text = data["data-lean-" + field].encode("utf-16-le")
                file, *ranges = map(int, data["data-lean-" + field.rstrip("s") + "-hints"].split())
                for start, end, value in zip(*[iter(ranges)] * 3):
                    yield (text[2*start:2*end].decode("utf-16-le"),
                           self.values[f"lean-value-{file}-{value}"])

        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "Main.lean"\n')
            (base / "Main.lean").write_text(
                "/-- A grouped context and a local proof. -/\n"
                "theorem pair (𝒜 β : Prop) (p : 𝒜) (q : β) : β ∧ 𝒜 := by\n"
                "  have h : 𝒜 ∧ β := ⟨p, q⟩\n"
                "  let n : Nat := Nat.succ 1\n"
                "  exact h.symm\n"
            )

            def build(*flags):
                result = run(*flags, cwd=base)
                self.assertEqual(result.returncode, 0, result.stderr)
                page = Hovers()
                html = (base / "out/html/index.html").read_text()
                page.feed(html)
                return page, html, result.stderr

            page, default, _ = build("-a")
            self.assertIn("data-lean-goal-hints", default)
            self.assertNotIn("data-lean-type-hints", default)
            self.assertNotIn("data-lean-expr-hints", default)
            self.assertEqual(dict(page.terms(page.steps[2], "goals"))["h"]["data-lean-type"], "𝒜 ∧ β")
            _, explicit, log = build("--hover-depth", "1", "-a")
            self.assertEqual(default, explicit)
            self.assertIn("reused Lean analysis for 1/1 files", log)

            page, _, _ = build("-r", "2", "-a2")
            terms = dict(page.terms(page.steps[2], "goals"))
            for h in (page.binders["h"], terms["h"]):
                nested = dict(page.terms(h, "type"))
                self.assertEqual(nested["𝒜 ∧ β"]["data-lean-expr"], "And 𝒜 β")
                for value in nested.values():
                    self.assertNotIn("data-lean-type-hints", value)
                    self.assertNotIn("data-lean-expr-hints", value)
            # The same term at the top level still has its own nested tooltip.
            self.assertIn("data-lean-type-hints", terms["β"])

            for flags in (("-a2",), ("-a", "--hover-depth", "-1")):
                page, _, log = build(*flags)
                state = page.steps[2]
                self.assertIn("𝒜 β : Prop", state["data-lean-goals"])
                self.assertIn("n : Nat := ", state["data-lean-goals"])
                terms = dict(page.terms(state, "goals"))
                self.assertEqual(terms["n"]["data-lean-type"], "Nat")
                self.assertEqual(terms["β ∧ 𝒜"]["data-lean-expr"], "And β 𝒜")
                self.assertEqual(terms["h"]["data-lean-type"], "𝒜 ∧ β")
                self.assertEqual(terms["h"]["data-lean-def"], "index.html#" + page.binders["h"]["id"])
                nested = dict(page.terms(terms["h"], "type"))
                self.assertEqual(nested, dict(page.terms(page.binders["h"], "type")))
                self.assertEqual(nested["𝒜 ∧ β"]["data-lean-expr"], "And 𝒜 β")
                self.assertEqual(nested["β"], terms["β"])
                self.assertEqual(dict(page.terms(nested["β"], "type"))["Prop"]["data-lean-type"], "Type")
                self.assertEqual(dict(page.terms(nested["𝒜 ∧ β"], "expr"))["𝒜"], terms["𝒜"])
                self.assertEqual(page.steps[-1]["data-lean-goals"], "no goals")
                self.assertNotIn("data-lean-goal-hints", page.steps[-1])
            self.assertIn("reused Lean analysis for 1/1 files", log)

            page, html, log = build("-A", "--hover-depth", "0")
            self.assertIn("reused Lean analysis for 1/1 files", log)
            self.assertNotIn("data-lean-", html)
            self.assertFalse(page.steps)
            self.assertIn("This graph uses Lean's elaborated types",
                          (base / "out/html/dependencies.html").read_text())
            _, html, log = build("-a1")
            self.assertIn("reused Lean analysis for 1/1 files", log)
            self.assertEqual(default, html)

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_lean_hover_markdown_links(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "Main.lean"\n')
            (base / "Main.lean").write_text(
                "/-- A library (usually [GMP](https://gmplib.org/)).\n"
                "See [`x[i] < y` & <more>]\n  (http://example.org/a_(b)?x=1&y=2#ref).\n"
                "`[literal](https://example.org/)` and [L/K](x).\n"
                "```lean\n-- [literal](https://example.org/)\n```\n"
                "[unsafe](javascript:alert(1)) [unfinished](https://example.org/ -/\n"
                "def exampleValue := 1\n"
            )
            result = run("--lean-hover", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = (base / "out/html/index.html").read_text()
            for wrapper in ('"lean-doc"', 'lean-plain-doc'):
                doc = re.search(fr'<div class={wrapper}>\s*(A library.*?)</div>', html, re.S)
                self.assertIsNotNone(doc, wrapper)
                self.assertIn('(usually <a href="https://gmplib.org/">GMP</a>).', doc[1])
                self.assertIn('<a href="http://example.org/a_(b)?x=1&amp;y=2#ref">'
                              '<code>x[i] &lt; y</code> &amp; &lt;more&gt;</a>.', doc[1])
                self.assertIn('<code>[literal](https://example.org/)</code> and [L/K](x).', doc[1])
                self.assertIn('[unsafe](javascript:alert(1)) [unfinished](https://example.org/', doc[1])
                self.assertEqual(doc[1].count("<a "), 2)

    def test_markdown_links_in_lean_prose_without_elaboration(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "Main.lean"\n')
            (base / "Main.lean").write_text(
                "/-! See [the guide](https://example.org/guide). -/\n"
                "/-- @nl [Details](https://example.org/a%20b) about $[f](x)$. -/\n"
                "def exampleValue := 1\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = (base / "out/html/index.html").read_text()
            self.assertIn('See <a href="https://example.org/guide">the guide</a>.', html)
            self.assertIn('<a href="https://example.org/a%20b">Details</a> about '
                          '<span class=math>$[f](x)$</span>.', html)

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_lean_hover_capture_defaults_and_local_overrides(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "Main.lean"\n')
            (base / "Main.lean").write_text(
                "/-!\n@capture block\n@name First group\n"
                "@nl Shared description with $n$.\n@formula n = 2\n"
                "@proof By calculation.\n-/\n"
                "namespace First\n"
                "/-- A <safe> & ordinary comment. Use `x < y`. -/\ndef plain := 1\n"
                "/--\n@name A sum\n@nl Add $1$ to the argument.\n"
                "@formula f(n) = n + 1\n@proof By definition.\n-/\n"
                "def plus (n : Nat) := n + 1\n"
                "def member := 2\ndef other := member\nend First\n--myne:end\n"
                "/-!\n@name Second group\nA different description.\n-/\n"
                "namespace Second\ndef member := 3\nend Second\n--myne:end\n"
                "def outside := 4\n"
                "/-- Test uses. -/\n"
                "def useAll (member : Nat) := (First.plain, First.plus 3, First.member,\n"
                "  Second.member, First.other, member, outside)\n"
            )
            result = run("--lean-hover", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = (base / "out/html/index.html").read_text()
            docs = dict(re.findall(r'<template id="([^"]+)">(.*?)</template>', html, re.S))
            uses = html.split("useAll</span>")[-1].split("</code>")[0]

            def doc_for(name):
                hit = re.search(r'<span class=lean-hint ([^>]*)>' + re.escape(name) + r'</span>', uses)
                self.assertIsNotNone(hit, name)
                key = re.search(r'data-lean-doc="([^"]+)"', hit[1])
                return docs[key[1]] if key else None

            self.assertIn('A &lt;safe&gt; &amp; ordinary comment.', doc_for("First.plain"))
            self.assertIn('<code>x &lt; y</code>', doc_for("First.plain"))
            plus = doc_for("First.plus")
            self.assertIn('<strong class=lean-doc-title>A sum</strong>', plus)
            self.assertIn('<span class=math>$1$</span>', plus)
            self.assertIn('<div class=math>$$f(n) = n + 1$$</div>', plus)
            self.assertIn('<em>Proof.</em> By definition.', plus)
            self.assertNotIn("@", plus)
            for name in ("First.plain", "First.plus"):
                self.assertNotIn("Shared description", doc_for(name))
                self.assertNotIn("First group", doc_for(name))
            shared = doc_for("First.member")
            self.assertIn('<strong class=lean-doc-title>First group</strong>', shared)
            self.assertIn('Shared description with <span class=math>$n$</span>', shared)
            self.assertIn('<div class=math>$$n = 2$$</div>', shared)
            self.assertIn('<em>Proof.</em> By calculation.', shared)
            self.assertEqual(doc_for("First.other"), shared)
            self.assertEqual(list(docs.values()).count(shared), 1)
            self.assertIn("A different description.", doc_for("Second.member"))
            self.assertIsNone(doc_for("outside"))
            self.assertIsNone(doc_for("member"))
            self.assertNotIn('Described in <a', html)
            # Two declarations with the same short name in different groups
            # and a shadowing parameter must all resolve to distinct targets.
            targets = set()
            for name in ("First.member", "Second.member", "member"):
                match = re.search(r'data-lean-def="index.html#([^"]+)"[^>]*>'
                                  + re.escape(name) + '</span>', uses)
                self.assertIsNotNone(match, name)
                self.assertRegex(html, r'id="' + match[1] + r'"[^>]*>member</span>')
                targets.add(match[1])
            self.assertEqual(len(targets), 3)
            self.assertNotRegex(uses, r'data-lean-def="[^"]+"[^>]*>outside</span>')

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_structure_field_hover_docs(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "Main.lean").write_text(
                "/-!\n@capture block\n@name Machines\n@nl Shared description.\n-/\n"
                "structure TM' where\n"
                "  /-- The finite type of states -/\n  Q : Type\n"
                "  /-- The finite type of tape symbols -/\n  Γ : Type\n"
                "  q₀ : Q\n--myne:end\n"
                "/-- Reset the machine. -/\n"
                "def reset (M : TM') (q : M.Q) (a : M.Γ) : M.Q := M.q₀\n"
            )
            result = run("-H", "-i", "Main.lean", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = (base / "out/html/index.html").read_text()
            docs = dict(re.findall(r'<template id="([^"]+)">(.*?)</template>', html, re.S))
            for field, comment in (("Q", "The finite type of states"),
                                   ("Γ", "The finite type of tape symbols"),
                                   ("q₀", "Shared description.")):
                # The field binder, local uses in later fields and projections
                # outside the structure must share one doc and one destination.
                hits = [dict(re.findall(r'([\w-]+)="([^"]*)"', attrs))
                        for attrs in re.findall(r'<span class=lean-hint ([^>]*)>'
                                                + field + r'</span>', html)]
                self.assertEqual(hits[-1]["data-lean-expr"], "TM'." + field)
                doc = hits[-1].get("data-lean-doc")
                self.assertIn(comment, docs.get(doc, ""), field)
                self.assertTrue(all(hit.get("data-lean-doc") == doc for hit in hits))
                for hit in hits[1:]:
                    self.assertEqual(hit["data-lean-def"], "index.html#" + hits[0]["id"])

    @unittest.skipUnless(shutil.which("node"), "Node.js is required")
    def test_expression_tooltip_and_definition_shortcuts(self) -> None:
        script = r"""
const assert = require('assert');
const runtime = require('fs').readFileSync(process.argv[1], 'utf8');
for (const platform of ['Win32', 'MacIntel']) {
  const listeners = {}, visits = [];
  class Element {
    dataset = {};
    style = {};
    classList = {add() {}, remove() {}};
    children = [];
    append(...items) { this.children.push(...items); }
    contains(el) {
      return this.children.some(child => child === el || (child instanceof Element && child.contains(el)));
    }
    remove() { document.body.children = document.body.children.filter(el => el !== this); }
    replaceChildren() { this.children = []; }
    getBoundingClientRect() { return {top:50,bottom:65,left:10}; }
    getClientRects() { return [this.getBoundingClientRect()]; }
    closest() { return this; }
    setAttribute() {}
    removeAttribute() {}
    addEventListener() {}
  }
  const term = new Element();
  const document = {
    body: new Element(),
    documentElement: {classList:{toggle() {}}},
    createElement: () => new Element(),
    getElementById: id => values[id],
    querySelector: selector => selector === '.lean-hint' ? term : null,
    querySelectorAll: () => [],
    addEventListener: (name, fn) => (listeners[name] ??= []).push(fn)
  };
  let cleared = 0;
  const window = {
    addEventListener() {}, location:{assign:url=>visits.push(url)},
    getSelection:()=>({removeAllRanges(){cleared++;}})
  };
  require('vm').runInNewContext(runtime, {window, document, Element, navigator:{platform}, clearTimeout});
  listeners.DOMContentLoaded[0]();
  const dispatch = (name, props) => {
    const event = {type:name, target:term, button:0, preventDefault(){this.defaultPrevented=true}, ...props};
    for(const listener of listeners[name])listener(event);
    return !!event.defaultPrevented;
  };
  const values = {
    'lean-value-2-1': {dataset:{leanExpr:'Type',leanType:'Type 1'}},
    'lean-value-2-2': {dataset:{leanExpr:'Formula',leanType:'Type',leanTypeHints:'2 0 4 1'}},
    'lean-value-2-3': {dataset:{leanExpr:'𝒜', leanType:'Formula',leanTypeHints:'2 0 7 2'}},
    'lean-value-2-4': {dataset:{leanExpr:'Formula.and 𝒜 𝒜',leanType:'Formula',leanTypeHints:'2 0 7 2'}}
  };
  const modifier = platform === 'MacIntel' ? {metaKey:true} : {ctrlKey:true};
  term.dataset = {leanRange:'5 12', leanExpr:'Formula.and B A', leanType:'Formula'};
  const tooltip = document.body.children[0];
  dispatch('pointerover', {});
  const fields = () => tooltip.children[0].children.map(el => el.textContent);
  assert.deepStrictEqual(fields(), ['Expression', 'Formula.and B A', 'Type', 'Formula']);
  const expression = tooltip.children[0].children[1];
  tooltip.querySelector = selector => selector === '.' + expression.className ? expression : null;
  const links = [];
  tooltip.querySelectorAll = selector => selector === '.lean-hint, a[href]' ? links : [];
  term.focus = expression.focus = function() { document.activeElement = this; };
  term.focus();
  expression.scrollHeight = expression.clientHeight = 80;
  assert(!dispatch('keydown', {key:'Tab'}));
  expression.scrollHeight = 800;
  assert(dispatch('keydown', {key:'Tab'}));
  assert.strictEqual(document.activeElement, expression);
  assert(dispatch('keydown', {key:'Tab', shiftKey:true, target:expression}));
  assert.strictEqual(document.activeElement, term);
  expression.scrollHeight = 80;
  links.push(new Element(), new Element());
  links[0].focus = links[1].focus = term.focus;
  assert(dispatch('keydown', {key:'Tab'}));
  assert.strictEqual(document.activeElement, links[0]);
  assert(!dispatch('keydown', {key:'Tab', target:links[0]}));
  assert.strictEqual(document.activeElement, links[0]);
  links[1].focus();
  assert(!dispatch('keydown', {key:'Tab', target:links[1]}));
  assert.strictEqual(document.activeElement, term);
  dispatch('keydown', {key:'Escape'});
  assert(tooltip.hidden);
  delete term.dataset.leanExpr;
  dispatch('pointerover', {});
  assert.deepStrictEqual(fields(), ['Type', 'Formula']);
  assert(!dispatch('click', modifier));
  assert(!dispatch('dblclick', {}));
  term.dataset.leanDef = 'section-002.html#lean-def-2-9';
  assert(!dispatch('click', {}));
  assert(!dispatch('click', platform === 'MacIntel' ? {ctrlKey:true} : {metaKey:true}));
  assert(!dispatch('click', {...modifier, button:2}));
  assert(!dispatch('dblclick', {shiftKey:true}));
  assert(dispatch('dblclick', {}));
  assert.strictEqual(cleared, 1);
  assert(dispatch('click', modifier));
  assert(dispatch('keydown', {...modifier, key:'Enter'}));
  assert.deepStrictEqual(visits, Array(3).fill(term.dataset.leanDef));

  // Move from a type into the operator and then its type, keeping the
  // previous boxes available. Printed ranges count UTF-16 code units.
  term.dataset = {leanRange:'0 1',leanExpr:'h',leanType:'𝒜 ⋏ 𝒜',leanTypeHints:'2 0 2 3 5 7 3 0 7 4'};
  dispatch('pointerover', {});
  const parts=tooltip.children[0].children[3].children;
  assert.deepStrictEqual(parts.map(el=>el.textContent),['𝒜',' ⋏ ','𝒜']);
  assert.equal(parts[1].dataset.leanRange,'0 7');
  dispatch('pointerover',{target:parts[1]});
  const child=document.body.children[1];
  const formula=child.children[0].children[3].children[0];
  assert.equal(formula.textContent,'Formula');
  dispatch('pointerover',{target:formula});
  assert.equal(document.body.children[2].children[0].children[3].children[0].textContent,'Type');
  dispatch('keydown',{key:'Escape'});
  assert.equal(document.body.children.length,2);
  dispatch('keydown',{key:'Escape'});
  assert.equal(document.body.children.length,1);
  assert(!tooltip.hidden);
  dispatch('keydown',{key:'Escape'});
  assert(tooltip.hidden);
}
"""
        result = subprocess.run(
            [shutil.which("node"), "-e", script, str(REPO / "assets/runtime.js")],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_tex_bibliography_failure_reports_line_and_refreshes_html(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "src").mkdir()
            (base / "myne.toml").write_text(
                'root = "main.lean"\nformat = "both"\ntexRoot = "src/document.tex"\n'
            )
            (base / "refs.bib").write_text("@article{sample, title={Sample}}\n")
            document = base / "src/document.tex"

            def tex(bib: str) -> str:
                return (
                    "\\documentclass{article}\n"
                    "\\begin{document}\n"
                    "\\input{../chapter.lean}\n"
                    f"\\bibliography{{{bib}}}\n"
                    "\\end{document}\n"
                )

            document.write_text(tex("../refs"))
            (base / "main.lean").write_text("/-! \\title{Test}\n\\input{chapter.lean}\n-/")
            chapter = base / "chapter.lean"
            chapter.write_text("/-! \\section{Main}First version. -/\n")
            first = run(cwd=base)
            self.assertEqual(first.returncode, 0, first.stderr)
            old_tex = (base / "out/tex/src/document.tex").read_text()
            chapter.write_text("/-! \\section{Main}Second version. -/\n")
            document.write_text(tex("refs"))
            second = run(cwd=base)
            self.assertNotEqual(second.returncode, 0)
            self.assertIn("src/document.tex:4: \\bibliography{refs} requires src/refs.bib", second.stderr)
            self.assertIn("use \\bibliography{../refs} here", second.stderr)
            self.assertIn("Second version.", (base / "out/html/section-001.html").read_text())
            self.assertEqual(old_tex, (base / "out/tex/src/document.tex").read_text())

    def test_web_paragraph_breaks_only_separate_prose(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "main.lean").write_bytes(
                b"/-!\r\n## Theory of Computation\r\n\r\n"
                b"Start with a machine.\r\n\r\n"
                b"\\subsection{Turing Machines}  \r\n\r\n"
                b"We write $A$ for an\r\n    indented\r\n\tcontinuation.\r\n"
                b" \t\r\n\r\nAnother paragraph.\\\\Next line.\r\n\r\n"
                b"### Realizers\r\n\\label{realizers}\r\n\r\n"
                b"Work on \\emph{every} name.\r\n-/\r\n"
            )
            result = run("-i", "main.lean", "-f", "html", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            page = (base / "out/html/section-001.html").read_text()
            self.assertEqual(page.count("<br><br>"), 1)
            self.assertIn("for an indented continuation.<br><br>Another paragraph.<br>Next line.", page)
            self.assertRegex(page, r"Turing Machines</h2>\s*We write")
            self.assertRegex(page, r"Realizers</h2>\s*Work on <em>every</em> name.")

    def test_web_blocks_supply_their_own_spacing(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "main.tex").write_text(
                "\\section{Examples}\n\nA display.\n\n$$a+b$$\n\n"
                "A list.\n\n\\begin{itemize}\n\\item First\n\n\\item Second\n\\end{itemize}\n\n"
                "An equation.\n\n\\begin{equation}x=y\\end{equation}\n\n"
                "A final paragraph.\n\n$z$ is inline.\n"
            )
            result = run("-i", "main.tex", "-f", "html", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            page = (base / "out/html/section-001.html").read_text()
            self.assertEqual(page.count("<br><br>"), 1)
            self.assertIn('A final paragraph.<br><br><span class=math>$z$</span> is inline.', page)

    def test_latex_quotation_marks_render_on_web(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.tex"\nformat = "both"\n')
            source = (
                "\\documentclass{article}\n"
                "\\title{A ``Quoted'' Title}\n"
                "\\begin{document}\n"
                "\\section{``Opening''}\n"
                "``Outer \\textit{inner}'' and author's apostrophe; math $x''$.\n"
                "\\end{document}\n"
            )
            (base / "main.tex").write_text(source)

            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            title = (base / "out/html/index.html").read_text()
            section = (base / "out/html/section-001.html").read_text()
            generated_tex = (base / "out/tex/main.tex").read_text()

            self.assertIn("A &ldquo;Quoted&rdquo; Title", title)
            self.assertIn("&ldquo;Opening&rdquo;", title)
            self.assertIn("<h1><span class=heading-number>1</span> &ldquo;Opening&rdquo;</h1>", section)
            self.assertIn("&ldquo;Outer <em>inner</em>&rdquo;", section)
            self.assertIn("author's apostrophe", section)
            self.assertIn("<span class=math>$x''$</span>", section)
            self.assertIn("A ``Quoted'' Title", generated_tex)
            self.assertIn("``Outer \\textit{inner}''", generated_tex)

    def test_references_page_precedes_appendices(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text(
                'root = "main.lean"\nformat = "html"\nbibliography = ["refs.bib"]\n'
                '[web]\npageHeading = "subsection"\n'
            )
            (base / "refs.bib").write_text(
                '@article{sample, author={A. Author}, title={A paper}, year={2026}}\n'
            )
            (base / "main.lean").write_text(
                '/-! \\title{A document}\\section{Main}See \\cite{sample}. -/\n'
                '--myne:appendix_start Supplement\n'
                '/-! Appendix material. -/\n'
                '--myne:appendix_end\n'
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html_dir = base / "out/html"
            title = (html_dir / "index.html").read_text()
            main = (html_dir / "section-001.html").read_text()
            refs = (html_dir / "references.html").read_text()
            self.assertLess(title.index('href="references.html"'),
                            title.index('>Appendices</a>'))
            self.assertIn('nav-depth-1 heading-section references-group', title)
            self.assertIn('nav-depth-1 heading-subsection appendix-group', title)
            self.assertIn('href="references.html#ref-sample"', main)
            self.assertIn('<h1>References</h1>', refs)
            self.assertIn('Appendix material.', (html_dir / "subsection-003.html").read_text())

    def test_collapsible_sidebar(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            config = base / "myne.toml"
            manifest = ('root = "main.lean"\nformat = "both"\nbibliography = "refs.bib"\n'
                        '[web]\npageHeading = "subsection"\ntableOfContents = false\n')
            (base / "refs.bib").write_text('@article{ref, title={Paper}}\n')
            (base / "main.lean").write_text(
                r"/-! \title{Book}\chapter{First}\section{Parent}\subsection{Child}"
                r"\section{Sibling}\chapter{Second}\subsection{Skipped level}\cite{ref} -/" "\n"
                "/-- Example. -/\ntheorem exampleValue : True := by trivial\n"
                "--myne:appendix_start Supplement\n/-! More. -/\n--myne:appendix_end\n"
            )
            html = base / "out/html"

            def build(setting="", *flags):
                config.write_text(manifest + setting)
                result = run(*flags, cwd=base)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertNotIn("Lean analysis", result.stderr)
                return (html / "index.html").read_text()

            flat = build()
            tex = (base / "out/tex/main.tex").read_text()
            self.assertNotIn("sidebar-toggle", flat)
            self.assertNotIn("<details", flat)
            self.assertEqual(flat, build("collapsibleSidebar = false\n"))
            tree = build("collapsibleSidebar = true\n")
            self.assertIn("sidebar-toggle", tree)
            self.assertNotIn("sidebar-toggle", (html / "dependencies.html").read_text())
            self.assertNotIn("class=page-toc", tree)
            self.assertEqual(tex, (base / "out/tex/main.tex").read_text())
            self.assertEqual(tree, build("", "-C"))
            self.assertEqual(tree, build("collapsibleSidebar = false\n", "--collapsible-sidebar"))

            def sidebar(page):
                return (html / page).read_text().split("<nav class=toc-nav")[1].split("</nav>")[0]

            index = sidebar("index.html")
            self.assertEqual(index.count("<details>"), 4)
            self.assertNotIn("<details open>", index)
            self.assertIn(" Child</a></div></details><a ", index)
            self.assertIn(" Sibling</a></div></details><details><summary>", index)
            self.assertIn(" Skipped level</a></div></details><a ", index)
            self.assertIn(">References</a><details><summary>", index)
            self.assertIn(">Appendices</a></summary><div>", index)
            child = sidebar("subsection-003.html")
            self.assertEqual(child.count("<details open>"), 2)
            self.assertIn('href="subsection-003.html" aria-current="page"', child)
            self.assertEqual(sidebar("chapter-005.html").count("<details open>"), 1)
            self.assertEqual(sidebar("subsection-008.html").count("<details open>"), 1)
            self.assertNotIn("<details open>", sidebar("references.html"))

            config.write_text(manifest + 'collapsibleSidebar = "yes"\n')
            result = run(cwd=base)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("collapsibleSidebar must be true or false", result.stderr)

    def test_tex_output_rewrites_local_bibliography_paths(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "src").mkdir()
            (base / "myne.toml").write_text('root = "src/main.tex"\nformat = "tex"\n')
            (base / "src/kr.bst").write_text("% local bibliography style\n")
            (base / "src/refs.bib").write_text("@article{sample, title={Sample}}\n")
            (base / "src/main.tex").write_text(
                "\\documentclass{article}\n\\begin{document}\n"
                "\\bibliographystyle{kr}\n\\bibliography{refs}\n"
                "\\end{document}\n"
            )

            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            generated = (base / "out/tex/src/main.tex").read_text()
            self.assertIn(r"\bibliographystyle{src/kr}", generated)
            self.assertIn(r"\bibliography{src/refs}", generated)
            self.assertTrue((base / "out/tex/src/kr.bst").is_file())
            self.assertTrue((base / "out/tex/src/refs.bib").is_file())

    def test_latex_abstract_and_local_contents(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            config = base / "myne.toml"
            config.write_text(
                'root = "main.tex"\nformat = "html"\n[web]\npageHeading = "subsection"\n'
            )
            (base / "main.tex").write_text(
                r"\documentclass{article}" "\n"
                r"\title{A Test Paper}" "\n"
                r"\author{Ada $^1$\and Bob $^2$\\Institute}" "\n"
                r"\begin{document}\maketitle" "\n"
                r"\begin{abstract}A result about $x^2$.\end{abstract}" "\n"
                r"\section{Background}Overview." "\n"
                r"\subsection{First}Details." "\n"
                r"\subsection{Second}More details." "\n"
                r"\section{Translations}" "\n"
                r"\subsection{Third}Proof." "\n"
                r"\end{document}" "\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html_dir = base / "out/html"
            title = (html_dir / "index.html").read_text()
            background = (html_dir / "section-001.html").read_text()
            translations = (html_dir / "section-004.html").read_text()
            leaf = (html_dir / "subsection-002.html").read_text()

            self.assertIn(
                '<main><h1>A Test Paper</h1><p class=authors>'
                'Ada <span class=math>$^1$</span> and Bob '
                '<span class=math>$^2$</span><br>Institute</p>'
                '<section class=abstract>', title,
            )
            self.assertIn('<h2>Abstract</h2><p>A result about <span class=math>$x^2$</span>.', title)
            self.assertIn('aria-label="Document contents"', title)
            self.assertIn('href="section-001.html"><span class=heading-number>1</span> Background', title)
            self.assertIn('href="section-004.html"><span class=heading-number>2</span> Translations', title)
            self.assertIn('aria-label="On this page"', background)
            self.assertIn('href="subsection-002.html"><span class=heading-number>1.1</span> First', background)
            self.assertIn('href="subsection-003.html"><span class=heading-number>1.2</span> Second', background)
            self.assertIn('href="subsection-005.html"><span class=heading-number>2.1</span> Third', translations)
            self.assertNotIn('class=page-toc', leaf)
            self.assertNotIn('class=abstract', background)

            config.write_text(config.read_text() + 'tableOfContents = false\n')
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertNotIn('class=page-toc', (html_dir / "index.html").read_text())
            self.assertNotIn('class=page-toc', (html_dir / "section-001.html").read_text())

    def test_latex_itemize_and_enumerate_render_as_html_lists(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.tex"\nformat = "html"\n')
            (base / "main.tex").write_text(
                r"\begin{document}" "\n"
                "Shopping:\n"
                r"\begin{itemize}" "\n"
                r"\item Apples and $x$" "\n"
                r"\begin{enumerate}" "\n"
                r"\item Gala" "\n"
                r"\item Fuji" "\n"
                r"\end{enumerate}" "\n"
                r"\item \textbf{Bread}" "\n"
                r"\end{itemize}" "\n"
                r"Steps:" "\n"
                r"\begin{enumerate}" "\n"
                r"\item First" "\n"
                r"\item Second" "\n"
                r"\end{enumerate}" "\n"
                r"\end{document}" "\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = (base / "out/html/index.html").read_text()
            self.assertIn(
                "<ul><li>Apples and <span class=math>$x$</span> <ol>"
                "<li>Gala </li><li>Fuji </li></ol> </li>"
                "<li><strong>Bread</strong> </li></ul>",
                html,
            )
            self.assertIn("<ol><li>First </li><li>Second </li></ol>", html)

    def test_footnote_numbers_match_in_text_margin_and_mobile_list(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "main.tex").write_text(
                r"\section{First}A\footnote{One.} B\footnote{Two.}" "\n"
                r"\section{Next}C\footnote{See \emph{three}.}" "\n"
            )
            result = run("-i", "main.tex", "-f", "html", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = base / "out/html"
            first = (html / "section-001.html").read_text()
            next_page = (html / "section-002.html").read_text()
            for page, number, text in [
                (first, 1, "One."), (first, 2, "Two."), (next_page, 3, "See <em>three</em>."),
            ]:
                marker = f"<sup class=notemark>{number}</sup>"
                self.assertIn(f"{marker}<span class=sidenote>{marker} {text}</span>", page)
                self.assertIn(f'<li value="{number}">{text}</li>', page)

    def test_web_references_have_inline_numbers_math_and_title_links(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text(
                'root = "main.tex"\nformat = "html"\nbibliography = ["refs.bib"]\n'
            )
            (base / "main.tex").write_text(
                r"\title{References}" "\n"
                r"\section{Introduction}See \cite{alpha,beta} and \citet{alpha}." "\n"
                r"\section{Sources}\bibliography{refs}" "\n"
            )
            (base / "refs.bib").write_text(
                "@article{alpha,\n"
                r"author={Pe{\~{n}}aloza}, title={{OWL} $\mathcal{A}$}, "
                r"year={2025}, url={https://example.org/paper?a=1&b=2}}" "\n"
                "@article{beta,\n"
                r"author={Other Author}, title={Theory \(x^2\)}, "
                r"year={2024}, doi={10.1000/example}}" "\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html_dir = base / "out/html"
            intro = (html_dir / "section-001.html").read_text()
            sources = (html_dir / "section-002.html").read_text()
            refs = (html_dir / "references.html").read_text()
            title = (html_dir / "index.html").read_text()
            runtime = (html_dir / "runtime.js").read_text()

            self.assertIn(
                '<span class=citation id="cite-1">[<a href="references.html#ref-alpha">1</a>,'
                '<a href="references.html#ref-beta">2</a>]</span>', intro,
            )
            self.assertIn('data-ref-number="1" data-cite-anchor="cite-1"', intro)
            self.assertIn('data-ref-number="2" data-cite-anchor="cite-1"', intro)
            self.assertIn('data-ref-number="1" data-cite-anchor="cite-2"', intro)
            self.assertIn('<h1>References</h1><section class="references standalone">', refs)
            self.assertNotIn('class=references', sources)
            self.assertIn('href="references.html">References</a>', title)
            self.assertIn('<span class=reference-number>[1]</span>', intro)
            self.assertIn('<span class=reference-number>[2]</span>', intro)
            self.assertIn('<li class=reference-note data-note-id="cite-1-note-1">', intro)
            self.assertNotIn('<sup class=notemark>', intro)
            self.assertIn('href="https://example.org/paper?a=1&amp;b=2"', intro)
            self.assertIn('href="https://doi.org/10.1000/example"', refs)
            self.assertIn(
                '<i><a href="https://example.org/paper?a=1&amp;b=2">'
                'OWL $\\mathcal{A}$</a></i>', refs,
            )
            self.assertIn('OWL $\\mathcal{A}$', refs)
            self.assertIn('Theory \\(x^2\\)', refs)
            self.assertNotIn(r"{\~{n}}", refs)
            self.assertIn("renderMathInElement(document.body", runtime)
            self.assertIn(r"left:'\\('", runtime)

            (base / "main.tex").write_text(
                r"\title{References}See \cite{alpha}.\bibliography{refs}" "\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            single_page = (html_dir / "index.html").read_text()
            self.assertIn('<section class=references><h2>References</h2><ol>', single_page)
            self.assertIn('href="#ref-alpha"', single_page)
            self.assertFalse((html_dir / "references.html").exists())

    def test_web_reference_venue_and_editor_options(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            config = base / "myne.toml"
            config.write_text(
                'root = "main.tex"\nformat = "html"\nbibliography = "refs.bib"\n'
            )
            (base / "main.tex").write_text(
                r"\title{References}\section{Sources}\cite{article,chapter,direct}" "\n"
            )
            (base / "refs.bib").write_text(
                "@article{article, author={A. Author and B. Author and C. Author}, title={Article}, "
                "editor={E. Editor and F. Editor and G. Editor}, journal={Journal of Tests}, year={2026}}\n"
                "@incollection{chapter, author={B. Author}, title={Chapter}, "
                "booktitle={Collected Tests}, year={2025}}\n"
                "@misc{direct, editor={H. Editor and I. Editor and J. Editor}, title={Report}, "
                "venue={Test Archive}, publisher={Ignored Publisher}, year={2024}}\n"
            )

            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            references = (base / "out/html/references.html").read_text()
            self.assertIn(
                "A. Author, B. Author, et al. <i>Article</i>. Journal of Tests (2026)", references,
            )
            self.assertNotIn("E. Editor", references)
            self.assertIn("Chapter</i>. Collected Tests (2025)", references)
            self.assertIn("H. Editor, I. Editor, et al. (eds.) <i>Report</i>. Test Archive (2024)", references)
            self.assertNotIn("Ignored Publisher", references)

            config.write_text(
                'root = "main.tex"\nformat = "html"\nbibliography = "refs.bib"\n'
                '[web.references]\npublicationVenue = false\neditors = false\netAlAfter = 1\n'
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            references = (base / "out/html/references.html").read_text()
            self.assertNotIn("E. Editor", references)
            self.assertNotIn("Journal of Tests", references)
            self.assertNotIn("Collected Tests", references)
            self.assertNotIn("Test Archive", references)
            self.assertIn("A. Author et al. <i>Article</i>", references)

            config.write_text(
                'root = "main.tex"\nformat = "html"\nbibliography = "refs.bib"\n'
                '[web.references]\neditorsOnlyWithoutAuthors = false\n'
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            references = (base / "out/html/references.html").read_text()
            self.assertIn("Article</i>. Edited by E. Editor, F. Editor, et al.", references)

    @unittest.skipUnless(shutil.which("node"), "Node.js is required")
    def test_repeated_margin_notes_use_visual_distance(self) -> None:
        script = r"""
const assert = require('assert');
const fs = require('fs');
const vm = require('vm');
const positions = {a:100, b:170, c:300, d:700, e:710};
const refs = ['13', '13', '13', '13', '14'];
const keys = ['a', 'b', 'c', 'd', 'e'];
const notes = keys.map((key, index) => ({
  dataset: {citeAnchor:key, refNumber:refs[index], noteId:key}, hidden:false
}));
const mobile = keys.map(key => ({dataset:{noteId:key}, hidden:false})).reverse();
const mobileHidden = () => keys.map(key => mobile.find(note=>note.dataset.noteId===key).hidden);
const events = {};
let ready;
const document = {
  body: {dataset:{live:'0'}},
  addEventListener: (name, callback) => {if(name==='DOMContentLoaded')ready=callback;},
  querySelectorAll: selector => selector==='.reference-sidenote' ? notes : mobile,
  querySelector: () => null,
  getElementById: key => ({getBoundingClientRect:() => ({top:positions[key]})})
};
const window = {scrollY:0, addEventListener:(name,callback) => {events[name]=callback;}};
vm.runInNewContext(fs.readFileSync(process.argv[1], 'utf8'),
  {document,window,requestAnimationFrame:callback=>callback()});
ready();
assert.deepStrictEqual(notes.map(note=>note.hidden), [false,true,true,false,false]);
assert.deepStrictEqual(mobileHidden(), [false,true,true,false,false]);
positions.d=500;
events.resize();
assert.deepStrictEqual(notes.map(note=>note.hidden), [false,true,true,true,false]);
assert.deepStrictEqual(mobileHidden(), [false,true,true,true,false]);
"""
        result = subprocess.run(
            [shutil.which("node"), "-e", script, str(REPO / "assets/runtime.js")],
            capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stderr)

    @unittest.skipUnless(shutil.which("latexmk"), "latexmk is required")
    def test_watch_both_compiles_pdf_and_reports_latex_errors(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "src").mkdir()
            (base / "myne.toml").write_text('root = "src/main.tex"\nformat = "both"\n')
            (base / "src/custom.bst").write_text("% local BibTeX style asset\n")
            source = base / "src/main.tex"

            def tex(body: str) -> str:
                return ("\\documentclass{article}\n\\title{PDF preview}\n"
                        "\\begin{document}\n\\maketitle\n" + body + "\n\\end{document}\n")

            source.write_text(tex("First version."))
            log = base / "watch.log"
            with log.open("w") as stderr:
                proc = subprocess.Popen([str(MYNE), "-w"], cwd=base,
                                        stdout=subprocess.DEVNULL, stderr=stderr)
                try:
                    pdf = base / "out/tex/src/main.pdf"
                    deadline = time.monotonic() + 20
                    while not pdf.is_file():
                        self.assertIsNone(proc.poll(), "watch exited before generating PDF")
                        self.assertLess(time.monotonic(), deadline, log.read_text())
                        time.sleep(0.1)
                    self.assertTrue(pdf.read_bytes().startswith(b"%PDF"))
                    self.assertTrue((base / "out/tex/src/custom.bst").is_file())
                    self.assertIn('href="../tex/src/main.pdf"',
                                  (base / "out/html/index.html").read_text())
                    first_pdf = pdf.read_bytes()

                    source.write_text(tex(r"\undefinedcommand"))
                    deadline = time.monotonic() + 20
                    while "PDF compilation failed" not in log.read_text():
                        self.assertLess(time.monotonic(), deadline, log.read_text())
                        time.sleep(0.1)
                    self.assertEqual(pdf.read_bytes(), first_pdf)

                    source.write_text(tex("Second version."))
                    deadline = time.monotonic() + 20
                    while pdf.read_bytes() == first_pdf:
                        self.assertLess(time.monotonic(), deadline, log.read_text())
                        time.sleep(0.1)
                    self.assertIn("Second version.", (base / "out/tex/src/main.tex").read_text())
                finally:
                    proc.terminate()
                    proc.wait(timeout=5)

    @unittest.skipUnless(shutil.which("lean"), "Lean 4 is required")
    def test_elaborated_graph_resolves_notation_and_tactics_only_when_enabled(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text(
                'root = "main.lean"\nformat = "html"\n[web]\n'
                'dependencyGraph = "basic"\n'
            )
            (base / "main.lean").write_text(
                '/-! # Elaborated graph -/\n'
                '/-- @name Base -/\n'
                'def base (n : Nat) : Nat := n + 1\n\n'
                'notation "inc" => base\n\n'
                '/-- @name Seed -/\n'
                '@[simp] theorem seed : base 0 = 1 := by rfl\n\n'
                '/-- @name Notation -/\n'
                'theorem notation_theorem (n : Nat) : inc n = n + 1 := by rfl\n\n'
                '/-- @name Tactic -/\n'
                'theorem tactic_theorem : base 0 = 1 := by simp\n'
            )
            basic = run(cwd=base)
            self.assertEqual(basic.returncode, 0, basic.stderr)
            basic_graph = (base / "out/html/dependencies.html").read_text()
            self.assertIn("Warning: syntactic dependency graph.", basic_graph)
            self.assertIn("data-graph-page", basic_graph)
            self.assertNotIn('data-from="0" data-to="2"', basic_graph)
            self.assertNotIn('data-from="1" data-to="3"', basic_graph)

            full = run("--elaborated-deps", cwd=base)
            self.assertEqual(full.returncode, 0, full.stderr)
            full_graph = (base / "out/html/dependencies.html").read_text()
            self.assertIn('data-from="0" data-to="2"', full_graph)
            self.assertIn('data-from="1" data-to="3"', full_graph)
            self.assertIn("This graph uses Lean's elaborated types", full_graph)
            self.assertNotIn("Warning: syntactic dependency graph.", full_graph)

    @unittest.skipUnless(shutil.which("lean"), "Lean 4 is required")
    def test_failed_elaboration_does_not_retry_without_source_change(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.lean"\nformat = "html"\n')
            (base / "main.lean").write_text(
                'import MyneMissingModule\n'
                '/-! # Failure -/\n'
                '/-- @name Example -/\n'
                'theorem example : True := by trivial\n'
            )
            log = base / "watch.log"
            with log.open("w") as stderr:
                proc = subprocess.Popen(
                    [str(MYNE), "--watch", "--elaborated-deps"],
                    cwd=base, stdout=subprocess.DEVNULL, stderr=stderr,
                )
                try:
                    deadline = time.monotonic() + 15
                    while "Lean elaboration failed" not in log.read_text():
                        self.assertIsNone(proc.poll(), "watch exited before reporting failure")
                        self.assertLess(time.monotonic(), deadline, "Lean failure was not reported")
                        time.sleep(0.1)
                    time.sleep(1.2)
                    report = log.read_text()
                    self.assertEqual(report.count("Lean elaboration failed"), 1)
                    self.assertIn("0/1 files (0%): main.lean", report)
                    self.assertNotIn("(100%)", report)
                finally:
                    proc.terminate()
                    proc.wait(timeout=5)

    def test_declaration_map_in_html_and_tex(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text(
                'root = "main.lean"\nformat = "both"\n'
                '[declarationMap]\n'
                '"def" = "theorem"\n'
                '"def∇" = "def"\n'
                '"inductive∇" = "def"\n'
                '"custom lemma" = "lemma"\n'
                '"custom=lemma" = "lemma"\n'
                '"theorem" = "def"\n'
            )
            (base / "main.lean").write_text(
                '/-! # Mapped Declarations -/\n'
                '/-- @name Recursive definition -/\n'
                '@[simp] noncomputable def∇ recursive : Nat := 1\n\n'
                '/-- @name Recursive type -/\n'
                'inductive∇ Recursive where\n| base\n\n'
                '/-- @name Custom lemma -/\n'
                'private custom lemma result : True := by trivial\n\n'
                '/-- @name Quoted equals key -/\n'
                'custom=lemma result2 : True := by trivial\n\n'
                '/-- @name Builtin override -/\n'
                'theorem override : True := by trivial\n\n'
                '/-- @name Longest match -/\n'
                'def ordinary : Nat := 1\n\n'
                '/-- @name Boundary -/\n'
                'def∇Extra unrelated : Nat := 1\n'
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = (base / "out/html/index.html").read_text()
            tex = (base / "out/tex/main.tex").read_text()
            self.assertEqual(html.count('class="lean-block def"'), 3)
            self.assertEqual(html.count('class="lean-block lemma"'), 2)
            self.assertEqual(html.count('class="lean-block theorem"'), 1)
            self.assertEqual(html.count('class="lean-block code"'), 1)
            self.assertEqual(tex.count('\\begin{definition}'), 3)
            self.assertEqual(tex.count('\\begin{lemma}'), 2)
            self.assertEqual(tex.count('\\begin{theorem}'), 1)

    def test_named_appendix_markers_group_pages_after_main_text(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text(
                'root = "main.lean"\nformat = "both"\n'
                '[web]\npageHeading = "section"\n'
            )
            (base / "main.lean").write_text(
                "/-! # Appendix test\n\section{Main}\nMain content. -/\n"
                "--myne:appendix_start Supplementary Results\n"
                "/-! \subsection{Supplementary details}\nMoved appendix prose. -/\n"
                "/-- @name Appended theorem\n"
                "@nl\nThis theorem belongs in the appendix.\n"
                "@formula\n$$x = x$$\n-/\n"
                "theorem appended : True := by trivial\n"
                "--myne:appendix_end\n"
                "/-! \section{After appendix}\nThis remains in the main text. -/\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html_dir = base / "out/html"
            main = (html_dir / "section-001.html").read_text()
            after = (html_dir / "section-002.html").read_text()
            appendix_group = (html_dir / "section-003.html").read_text()
            appendix = (html_dir / "section-004.html").read_text()
            all_html = "\n".join(p.read_text() for p in sorted(html_dir.glob("*.html")))
            self.assertIn("Main content", main)
            self.assertIn("This remains in the main text", after)
            self.assertNotIn("Appended theorem", after)
            self.assertIn(
                "<h1><span class=heading-number>A</span> Appendix: Supplementary Results</h1>",
                appendix,
            )
            self.assertIn("<h1>Appendices</h1>", appendix_group)
            self.assertIn('href="section-004.html"', appendix_group)
            self.assertIn("Theorem A.1", appendix)
            self.assertIn("Supplementary details", appendix)
            self.assertIn("Moved appendix prose", appendix)
            self.assertIn("lean-block theorem", appendix)
            self.assertNotIn("--myne:appendix_", all_html)
            tex = (base / "out/tex/main.tex").read_text()
            appendix_tex = (base / "out/tex/main.myne-appendix.tex").read_text()
            self.assertLess(tex.index("\\section{After appendix}"), tex.index("\\appendix"))
            self.assertIn("\\input{main.myne-appendix.tex}", tex)
            self.assertLess(tex.index("\\appendix"), tex.index("\\end{document}"))
            self.assertEqual(tex.count("\\appendix"), 1)
            self.assertIn("\\section{Supplementary Results}", appendix_tex)
            self.assertIn("\\begin{theorem}[Appended theorem]", appendix_tex)
            self.assertNotIn("--myne:appendix_", tex)

    def test_included_lean_appendix_follows_root_tex_body(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.tex"\nformat = "tex"\n')
            (base / "main.tex").write_text(
                "\\documentclass{article}\n\\begin{document}\n"
                "\\section{Before}\n\\input{part.lean}\n"
                "\\section{After}\n\\end{document}\n"
            )
            (base / "part.lean").write_text(
                "/-! Main Lean prose. -/\n"
                "--myne:appendix_start Supplement\n"
                "/-! Appendix Lean prose. -/\n"
                "--myne:appendix_end\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            root_tex = (base / "out/tex/main.tex").read_text()
            main_tex = (base / "out/tex/part.tex").read_text()
            appendix_tex = (base / "out/tex/part.myne-appendix.tex").read_text()
            self.assertIn("Main Lean prose.", main_tex)
            self.assertNotIn("Appendix Lean prose.", main_tex)
            self.assertIn("\\section{Supplement}", appendix_tex)
            self.assertIn("Appendix Lean prose.", appendix_tex)
            self.assertLess(root_tex.index("\\section{After}"), root_tex.index("\\appendix"))
            self.assertLess(root_tex.index("\\appendix"),
                            root_tex.index("\\input{part.myne-appendix.tex}"))
            self.assertLess(root_tex.index("\\input{part.myne-appendix.tex}"),
                            root_tex.index("\\end{document}"))
            self.assertEqual(root_tex.count("\\appendix"), 1)

    def test_tex_root_uses_only_its_imports_and_places_appendices(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text(
                'root = "main.lean"\nformat = "both"\ntexRoot = "document.tex"\n'
            )
            (base / "document.tex").write_text(
                "\\documentclass{article}\n\\begin{document}\n"
                "\\input{first.lean}\n\\input{second.lean}\n"
                "\\section{Discussion}\n\\end{document}\n"
            )
            (base / "main.lean").write_text(
                "/-! # Web title\n\\input{web.lean}\n\\input{second.lean}\n-/\n"
            )
            (base / "web.lean").write_text(
                "/-! ## Web content -/\n"
                "--myne:appendix_start Web appendix\n/-! Web proof. -/\n--myne:appendix_end\n"
            )
            (base / "first.lean").write_text(
                "/-! First TeX chapter. -/\n"
                "--myne:appendix_start Proofs\n/-! Appendix proof. -/\n--myne:appendix_end\n"
            )
            (base / "second.lean").write_text("/-! ## Shared chapter -/\n")
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            tex = base / "out/tex"
            document = (tex / "document.tex").read_text()
            appendix = (tex / "first.myne-appendix.tex").read_text()
            self.assertFalse((tex / "web.tex").exists())
            self.assertFalse((tex / "main.tex").exists())
            self.assertLess(document.index("\\input{first.tex}"), document.index("\\input{second.tex}"))
            self.assertLess(document.index("\\section{Discussion}"), document.index("\\appendix"))
            self.assertLess(document.index("\\appendix"), document.index("\\end{document}"))
            self.assertIn("\\input{first.myne-appendix.tex}", document)
            self.assertIn("\\section{Proofs}", appendix)

    @unittest.skipUnless(shutil.which("latexmk"), "latexmk is required")
    def test_nested_tex_root_loads_sibling_document_class(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            source = base / "src"
            source.mkdir()
            (base / "myne.toml").write_text('root = "src/document.tex"\nformat = "tex"\n')
            (source / "localclass.cls").write_text(
                "\\ProvidesClass{localclass}\n"
                "\\DeclareOption{example}{\\newcommand{\\LocalText}{Local class.}}\n"
                "\\ProcessOptions\\relax\n\\LoadClass{article}\n"
            )
            (source / "document.tex").write_text(
                "\\documentclass[example]{localclass}\n"
                "\\begin{document}\n\\LocalText\n\\end{document}\n"
            )
            result = run("-P", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            generated = base / "out/tex/src"
            self.assertIn("\\documentclass[example]{src/localclass}",
                          (generated / "document.tex").read_text())
            self.assertTrue((generated / "document.pdf").is_file())

    @unittest.skipUnless(shutil.which("latexmk"), "latexmk is required")
    def test_pdf_build_resolves_unicode_lean_reference(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "root.tex"\nformat = "tex"\n')
            (base / "root.tex").write_text(
                "\\documentclass{article}\n% \\begin{document}\n"
                "\\begin{document}\n\\input{part.lean}\n\\end{document}\n"
            )
            (base / "part.lean").write_text(
                "/-! See \\cref{Demo.δ}. -/\n"
                "/-- A definition. -/\ndef Demo.δ : Nat := 0\n"
            )
            result = run("--pdf", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            tex = base / "out/tex"
            root = (tex / "root.tex").read_text()
            self.assertLess(root.index("\\usepackage{amsthm}"), root.index("\\usepackage{cleveref}"))
            self.assertLess(root.index("\\usepackage{cleveref}"), root.index("\\begin{document}\n\\input"))
            part = (tex / "part.tex").read_text()
            key = "myne-utf8:" + "Demo.δ".encode().hex()
            self.assertIn("\\label{" + key + "}", part)
            self.assertIn("\\cref{" + key + "}", part)
            self.assertIn("\\newlabel{" + key + "}", (tex / "root.aux").read_text())
            self.assertTrue((tex / "root.pdf").is_file())

    def test_lean_unicode_arrows_export_to_tex(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.lean"\nformat = "tex"\n')
            (base / "main.lean").write_text(
                "/-! # Unicode arrows\n"
                "The type is $Q × Γ ⇀ Q$, and the flags are $M↑$ and $M↓_n$.\n"
                "Other harpoons: $$↼ ↽ ↾ ↿ ⇁ ⇂ ⇃ ⇋ ⇌$$\n"
                "-/\n",
                encoding="utf-8",
            )
            with_pdf = bool(shutil.which("latexmk"))
            result = run(*(["--pdf"] if with_pdf else []), cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)

            tex = base / "out/tex"
            generated = (tex / "main.tex").read_text()
            self.assertIn(r"$Q \times \Gamma \rightharpoonup Q$", generated)
            self.assertIn(r"$M\uparrow$ and $M\downarrow_n$", generated)
            self.assertIn(
                r"$$\leftharpoonup \leftharpoondown \upharpoonright \upharpoonleft "
                r"\rightharpoondown \downharpoonright \downharpoonleft "
                r"\leftrightharpoons \rightleftharpoons$$",
                generated,
            )
            if with_pdf:
                self.assertTrue((tex / "main.pdf").is_file())

    def test_appendix_uses_configured_web_top_level(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text(
                'root = "main.lean"\n'
                '[web]\npageHeading = "subsection"\n'
            )
            (base / "main.lean").write_text(
                "/-! # Appendix headings -/\n"
                "--myne:appendix_start Supplemental proofs\n"
                "/-! Proof details. -/\n"
                "--myne:appendix_end\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            group = (base / "out/html/subsection-001.html").read_text()
            appendix = (base / "out/html/subsection-002.html").read_text()
            self.assertIn("<h1>Appendices</h1>", group)
            self.assertIn("Appendix: Supplemental proofs", appendix)
            self.assertIn("<span class=heading-number>A</span>", appendix)
            self.assertIn("nav-depth-0 heading-subsection appendix-group", appendix)

    def test_appendix_markers_reject_unmatched_commands(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.lean"\n')
            source = base / "main.lean"
            source.write_text("--myne:appendix_end\n/-! # Invalid -/\n")
            result = run(cwd=base)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("appendix_end without appendix_start", result.stderr)
            source.write_text("--myne:appendix_start Missing end\n/-! # Invalid -/\n")
            result = run(cwd=base)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("missing --myne:appendix_end", result.stderr)

    def test_declaration_map_rejects_invalid_values(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "main.lean").write_text('/-! # Invalid -/\n')
            (base / "myne.toml").write_text(
                'root = "main.lean"\n[declarationMap]\n"def∇" = "axiom"\n'
            )
            result = run(cwd=base)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("declarationMap", result.stderr)

    def test_basic_example(self) -> None:
        project = REPO / "examples/basic"
        result = run(cwd=project)
        self.assertEqual(result.returncode, 0, result.stderr)
        html = (project / "out/html/index.html").read_text()
        definitions = (project / "out/html/section-001.html").read_text()
        all_html = "\n".join(
            path.read_text() for path in sorted((project / "out/html").glob("*.html"))
        )
        tex = (project / "out/tex/sample.tex").read_text()
        for fragment in ("Basic Arithmetic Examples",
                         "<h1><span class=heading-number>1</span> Definitions</h1>",
                         "lean-block theorem", "Euclid", "katex/katex.min.js"):
            self.assertIn(fragment, all_html)
        self.assertIn(
            'href="section-001.html"><span class=heading-number>1</span> Definitions</a>',
            html,
        )
        self.assertIn("<span class=statement-label>Definition 1.1</span>", definitions)
        self.assertIn("<span class=statement-label>Theorem 2.1</span>", all_html)
        definition = definitions.index('<div class="lean-block def">')
        doc = definitions.index('<div class="lean-doc">', definition)
        prose = definitions.index("Given a natural number", doc)
        code = definitions.index('<pre class="lean-code">', prose)
        self.assertLess(definition, doc)
        self.assertLess(doc, prose)
        self.assertLess(prose, code)
        doc_content = definitions.split('<div class="lean-doc">', 1)[1].split(
            '</div><pre class="lean-code">', 1)[0]
        self.assertIn("Given a natural number", doc_content)
        self.assertIn("\\begin{definition}", tex)
        self.assertIn("\\begin{theorem}", tex)
        definition_tex = tex.split("\\begin{definition}", 1)[1].split(
            "\\end{definition}", 1)[0]
        self.assertIn("Given a natural number", definition_tex)
        self.assertIn("\\newtheorem{definition}{Definition}", tex)
        self.assertNotIn("\\begin{verbatim}", tex)
        self.assertNotIn("def add (", tex)
        self.assertNotIn("theorem add_symm (", tex)
        self.assertIn("\\bibliography{refs}", tex)
        self.assertTrue((project / "out/html/katex/fonts/KaTeX_Main-Regular.woff2").is_file())
        self.assertTrue((project / "out/tex/refs.bib").is_file())

    def test_thesis_example(self) -> None:
        project = REPO / "examples/thesis"
        result = run(cwd=project)
        self.assertEqual(result.returncode, 0, result.stderr)
        html = (project / "out/html/index.html").read_text()
        all_html = "\n".join(path.read_text() for path in
                             sorted((project / "out/html").glob("*.html")))
        self.assertIn("A Theory of Machine Intelligence Measures", html)
        self.assertIn('href="../tex/rpithes.pdf"', html)
        self.assertIn('href="section-001.html"><span class=heading-number>1</span> Acknowledgment</a>', html)
        self.assertIn('href="section-002.html"><span class=heading-number>2</span> Abstract</a>', html)
        self.assertIn('href="part-007.html">References</a>', html)
        self.assertIn("Abstract", all_html)
        self.assertIn("Acknowledgment", all_html)
        self.assertIn("References", all_html)
        self.assertIn("Programming System", all_html)
        self.assertIn("Machine Intelligence Measures", all_html)
        self.assertIn("Diagonal Halting Set", all_html)
        self.assertIn("ProgrammingSystem.K", all_html)
        self.assertIn("ProgrammingSystem.H", all_html)
        self.assertNotIn("--myne:end", all_html)
        root_tex = (project / "out/tex/rpithes.tex").read_text()
        self.assertIn("\\input{Chapters/rpichap1}", root_tex)
        self.assertIn("\\input{Chapters/rpichap2}", root_tex)
        self.assertIn("\\input{Chapters/rpichap3}", root_tex)
        self.assertIn("\\usepackage{amsthm}", root_tex)
        first_tex = (project / "out/tex/Chapters/rpichap1.tex").read_text()
        self.assertIn("\\begin{definition}[Programming System]", first_tex)
        self.assertNotIn("structure ProgrammingSystem", first_tex)
        second_tex = (project / "out/tex/Chapters/rpichap2.tex").read_text()
        self.assertIn("formal-measures literature", second_tex)
        third_tex = (project / "out/tex/Chapters/rpichap3.tex").read_text()
        self.assertIn("\\begin{definition}[Diagonal Halting Set]", third_tex)
        self.assertIn("\\label{ProgrammingSystem.H}", third_tex)
        self.assertNotIn("def ProgrammingSystem.H", third_tex)
        self.assertTrue((project / "out/tex/thesis.cls").is_file())
        self.assertTrue((project / "out/tex/rpi_seal.png").is_file())

    def test_logic_showcase(self) -> None:
        project = REPO / "examples/showcase"
        with tempfile.TemporaryDirectory() as temp:
            out = Path(temp)
            result = run("-o", temp, cwd=project)
            self.assertEqual(result.returncode, 0, result.stderr)
            index = (out / "html/index.html").read_text()
            self.assertIn('href="../tex/document.pdf"', index)
            self.assertIn("custom.css", index)
            self.assertIn("Every individual derivation", index)
            self.assertIn("gentzen1935", index)
            self.assertIn("Theorem 3.2</a>", index)
            self.assertIn("Theorem 6.3</a>", index)
            self.assertTrue((out / "html/custom.css").is_file())

            sections = sorted((out / "html").glob("section-*.html"))
            html = "\n".join(p.read_text() for p in sections)
            blocks = html.split('class="lean-block ')[1:]
            source = (project / "Chapters/Logic.lean").read_text()
            names = re.findall(
                r"^(?:noncomputable )?(?:inductive|abbrev|def|theorem) (\w+)",
                source, re.MULTILINE,
            )
            self.assertEqual(len(blocks), len(names))
            for name, block in zip(names, blocks):
                with self.subTest(name=name):
                    prose, code = block.split('<pre class="lean-code">', 1)
                    self.assertIn(name, code)
                    self.assertIn('class=statement-title', prose)
                    self.assertIn('<div class=math>$$', prose)
            self.assertIn("Formula.impl", blocks[0])
            self.assertNotIn("--myne:end", html)
            self.assertNotIn("@capture", html)
            self.assertIn(r"\mathrm{RAA}", html)
            self.assertIn(r"\varnothing \vdash", html)

            tex = (out / "tex/Chapters/Logic.tex").read_text()
            self.assertEqual(tex.count("$$"), 2 * len(names))
            for name in names:
                self.assertIn(r"\label{" + name + "}", tex)
            self.assertIn(r"\begin{theorem}[Strong completeness]", tex)
            self.assertIn(r"\begin{corollary}[Peirce's law]", tex)
            self.assertIn(r"\varnothing \vdash", tex)
            self.assertNotIn("theorem completeness", tex)
            document = (out / "tex/document.tex").read_text()
            self.assertIn(r"\bibliography{references}", document)
            self.assertIn(r"\input{Chapters/Logic.tex}", document)

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_logic_showcase_proofs(self) -> None:
        project = REPO / "examples/showcase"
        source = (project / "Chapters/Logic.lean").read_text()
        checks = """
open Propositional
example (Γ : Context) (A : Formula) :
    Derives Γ A ↔ Entails Γ A := adequacy
example (A B : Formula) : ∅ ⊢ ((A ⟶ B) ⟶ A) ⟶ A := peirce
example (A : Formula) : A ∉ (∅ : Context) := id
example (Γ Δ : Context) (A : Formula) (h : Γ ⊆ Δ) (a : A ∈ Γ) :
    Δ ⊢ A := Derives.hyp (h a)
example (Γ : Context) (A : Formula) (h : Γ ⊬ A) :
    ∃ v, v ⊨ Γ ∧ v ⊭ A := countermodel h
#print axioms Propositional.adequacy
#print axioms Propositional.peirce
"""
        result = subprocess.run(
            ["lean", "--stdin"], input=source + checks, text=True,
            cwd=project, capture_output=True,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("sorryAx", result.stdout)
        self.assertNotIn("declaration uses 'sorry'", result.stdout)

    def test_explicit_capture_with_member_comments(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "main.lean").write_text(
                "/-! # Grouped declarations -/\n"
                "/-!\n@name Doubling\n@capture block\n-/\n"
                "/-- Add a number to itself. -/\ndef double (n : Nat) := n + n\n\n"
                "/-- Unfold doubling. -/\n"
                "theorem double_eq_add (n : Nat) : double n = n + n := rfl\n"
                "--myne:end\n\n/-- Zero. -/\n"
                "theorem double_zero : double 0 = 0 := rfl\n"
            )
            result = run("-i", "main.lean", "-f", "both", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = (base / "out/html/index.html").read_text()
            _, first, second = html.split('class="lean-block')
            self.assertIn("def</span> double", first)
            self.assertIn("double_eq_add", first)
            self.assertIn("double_zero", second)
            self.assertNotIn("--myne:end", html)
            self.assertNotIn("@capture", html)
            tex = (base / "out/tex/main.tex").read_text()
            self.assertEqual(tex.count(r"\begin{definition}"), 1)
            self.assertEqual(tex.count(r"\begin{theorem}"), 1)
            self.assertIn(r"\label{double_eq_add}", tex)
            self.assertNotIn("theorem double_eq_add", tex)

    def test_implicit_capture_keeps_member_docs_in_code_only(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            source = (
                "/-! # Groups -/\n"
                "/-! Keep this paragraph outside the group. -/\n"
                "/-- Before. -/\ndef before := 0\n"
                "/-! @name Two facts\n@nl A shared statement.\n@proofReview pending\n-/\n"
                "/-- First member.\n@type invalid\n\\input{missing.lean}\n"
                "\\bibliography{missing}\n/- Nested. -/\n"
                "theorem fake : True := trivial\n-/\n"
                "theorem first : True := trivial\n\n"
                "/-- @name Second member -/\ntheorem second : True := first\n"
                "  --myne:end \t\n"
                "/-- After. -/\ndef after := 1\n"
            )
            (base / "main.lean").write_bytes(source.replace("\n", "\r\n").encode())
            result = run("-i", "main.lean", "-f", "both", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertNotIn("warning:", result.stderr)
            page = (base / "out/html/index.html").read_text()
            tex = (base / "out/tex/main.tex").read_text()
            graph = (base / "out/html/dependencies.html").read_text()
            self.assertEqual(page.count('class="lean-block '), 3)
            self.assertIn('class="lean-block theorem"', page)
            self.assertIn("Proof review: Pending", page)
            self.assertIn("Review applies to the first declaration only.", page)
            self.assertIn("Keep this paragraph outside the group.", page)
            self.assertIn("A shared statement.", page)
            self.assertNotIn("--myne:end", page)
            code = page.split('<pre class="lean-code"><code>')[2].split("</code>")[0]
            for text in ("/-- First member.", "@name Second member", "@type invalid"):
                self.assertIn(text, code)
                self.assertNotIn(text, page.replace(code, ""))
                self.assertNotIn(text, tex)
                self.assertNotIn(text, graph)
            self.assertEqual(tex.count(r"\begin{theorem}"), 1)
            self.assertIn(r"\begin{theorem}[Two facts]", tex)
            self.assertIn(r"\label{first}", tex)
            self.assertIn(r"\label{second}", tex)
            self.assertNotIn(r"\label{fake}", tex)
            self.assertNotIn(">fake</text>", graph)

    def test_untagged_implicit_capture_warns_once_and_still_renders(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "main.lean").write_text(
                "/-! # Groups -/\n"
                "/-! A plain paragraph. -/\n"
                "/-! Untagged group. -/\n"
                "/-- @name A member -/\ndef first := 0\n\ndef second := first\n"
                "--myne:end\n"
                "/-! @name Another group -/\ndef third := 2\n--myne:end"
            )
            result = run("-i", "main.lean", "-f", "both", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stderr.count("warning:"), 1, result.stderr)
            self.assertIn("main.lean:3", result.stderr)
            self.assertIn("no @ tags", result.stderr)
            page = (base / "out/html/index.html").read_text()
            self.assertEqual(page.count('class="lean-block def"'), 2)
            self.assertIn("Untagged group.", page)
            self.assertIn("Another group", page)
            self.assertIn("def</span> second", page)
            tex = (base / "out/tex/main.tex").read_text()
            self.assertEqual(tex.count(r"\begin{definition}"), 2)
            self.assertNotIn("A member", tex)

    def test_legacy_explicit_capture_warns_once_and_preserves_groups(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            source = base / "main.lean"
            legacy = (
                "/-! Keep this paragraph outside the group. -/\n"
                "/--\n@name Doubling\n@capture block\n@nl A pair of definitions.\n-/\n"
                "def double (n : Nat) := n + n\n\n"
                "/-- A member. -/\ndef four := double 2\n--myne:end\n"
                "/-- @capture block -/\ntheorem checkFour : four = 4 := by rfl\n--myne:end\n"
            )
            source.write_text(legacy)
            result = run("-i", "main.lean", "-f", "both", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stderr.count("warning:"), 1, result.stderr)
            self.assertIn("main.lean:2", result.stderr)
            self.assertIn("2 legacy /-- captures", result.stderr)
            self.assertIn("/-! ... -/ for @capture block", result.stderr)
            files = [base / "out" / name for name in ("html/index.html", "html/dependencies.html",
                                                      "tex/main.tex")]
            expected = [path.read_bytes() for path in files]
            self.assertEqual(expected[0].count(b'class="lean-block '), 2)
            self.assertIn(b"\\label{four}", expected[2])

            source.write_text(legacy.replace("/--\n@name", "/-!\n@name")
                                    .replace("/-- @capture", "/-! @capture"))
            result = run("-i", "main.lean", "-f", "both", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertNotIn("warning:", result.stderr)
            self.assertEqual([path.read_bytes() for path in files], expected)

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_legacy_capture_allows_lean_analysis(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "Main.lean").write_text(
                "/--\n@name Two facts\n@capture block\n@nl A shared description.\n-/\n"
                "theorem first : True := by trivial\n"
                "theorem second : True := by exact first\n--myne:end\n"
                "/-- Reuse the second fact. -/\ntheorem third : True := by exact second\n"
            )
            result = run("-i", "Main.lean", "-a", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("warning: Main.lean:1", result.stderr)
            self.assertIn("1/1 files (100%)", result.stderr)
            html = (base / "out/html/index.html").read_text()
            self.assertIn("data-lean-goals", html)
            self.assertNotIn("@capture", html)
            graph = (base / "out/html/dependencies.html").read_text()
            self.assertIn("This graph uses Lean's elaborated types", graph)
            self.assertIn("class=dependency-edge", graph)

    def test_capture_requires_valid_directive_and_matching_marker(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            for source, error in (
                ("/-- @capture block -/\ndef a := 0", "missing --myne:end"),
                ("/-- @capture nope -/\ndef a := 0\n--myne:end", "@capture block"),
                ("/-- A declaration. -/\ndef a := 0\n--myne:end", "without a preceding"),
                ("/-! @capture block -/\n--myne:end", "empty"),
                ("/-! @capture nope -/\ndef a := 0\n--myne:end", "@capture block"),
                ("def a := 0\n--myne:end", "without a preceding"),
            ):
                with self.subTest(source=source):
                    (base / "main.lean").write_text(source)
                    result = run("-i", "main.lean", cwd=base)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn(error, result.stderr)

    def test_capture_marker_ignores_block_comments_and_requires_end(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.lean"\n')
            source = base / "main.lean"
            source.write_text(
                "/-! # Capture -/\n"
                "/-!\n@capture block\nA group.\n-/\n"
                "def first : Nat := 1\n\n"
                "/-\n--myne:end\n-/\n"
                "/-! Inner module comment. -/\n"
                'def text := r#"a " raw string\n--myne:end\n"#\n'
                "/-- Member. -/\n"
                "def second : Nat := 2\n"
                "--myne:end \t\n"
                "/-- Later. -/\ndef third : Nat := 3\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = (base / "out/html/index.html").read_text()
            self.assertEqual(html.count('class="lean-block'), 2)
            self.assertIn("def</span> second", html)
            self.assertIn("def</span> third", html)
            source.write_text(source.read_text().replace(
                "def second : Nat := 2\n--myne:end \t", "def second : Nat := 2"))
            failed = run(cwd=base)
            self.assertNotEqual(failed.returncode, 0)
            self.assertIn("missing --myne:end", failed.stderr)

    def test_explicit_lean_include_graphic_and_cycle(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "sub").mkdir()
            (base / "myne.toml").write_text('root = "root.tex"\nformat = "both"\n')
            (base / "root.tex").write_text(
                "\\documentclass{article}\\title{Synthetic}\\begin{document}"
                "\\input{sub/child.lean}\\end{document}")
            (base / "sub/child.lean").write_text(
                "/-! # Mixed Chapter\n# Mixed Section -/\n"
                "/-- Image \\includegraphics{icon.png} -/\n"
                "structure Example where\n  value : Nat\n\n"
                "/-- A small lemma. -/\n@[simp] lemma small : True := by trivial\n")
            (base / "sub/icon.png").write_bytes(b"image bytes")
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            chapter = (base / "out/html/chapter-001.html").read_text()
            html = (base / "out/html/section-002.html").read_text()
            self.assertIn("nav-depth-0 heading-chapter", chapter)
            self.assertIn("nav-depth-1 heading-section", chapter)
            self.assertIn('src="sub/icon.png"', html)
            self.assertIn("lean-block def", html)
            self.assertIn("lean-block lemma", html)
            self.assertIn("<span class=statement-label>Definition 1.1.1</span>", html)
            self.assertIn("<span class=statement-label>Lemma 1.1.2</span>", html)
            self.assertIn("\\input{sub/child.tex}", (base / "out/tex/root.tex").read_text())
            child_tex = (base / "out/tex/sub/child.tex").read_text()
            self.assertIn("\\includegraphics{sub/icon.png}", child_tex)
            self.assertIn("\\begin{lemma}", child_tex)
            self.assertNotIn("lemma small : True", child_tex)
            (base / "root.tex").write_text("\\input{sub/child.lean}\\input{missing}")
            failed = run(cwd=base)
            self.assertNotEqual(failed.returncode, 0)
            self.assertIn("missing include", failed.stderr)
            (base / "root.tex").write_text("\\input{sub/other}")
            (base / "sub/other.tex").write_text("\\input{../root}")
            failed = run(cwd=base)
            self.assertNotEqual(failed.returncode, 0)
            self.assertIn("cycle", failed.stderr)

    def test_name_on_next_line(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "main.lean").write_bytes(
                b"/-! # Names -/\r\n/--\r\n@name\r\n\r\n  Computable functions  \r\n"
                b"This is body text.\r\n-/\r\ntheorem computable : True := trivial\r\n\r\n"
                b"/--\r\n@name\r\n@nl\r\nAn unnamed statement.\r\n-/\r\n"
                b"theorem unnamed : True := computable\r\n"
            )
            result = run("-i", "main.lean", "-f", "both", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = (base / "out/html/index.html").read_text()
            tex = (base / "out/tex/main.tex").read_text()
            graph = (base / "out/html/dependencies.html").read_text()
            self.assertIn('<span class=statement-title> — Computable functions</span>', html)
            self.assertEqual(html.count("Computable functions"), 1)
            self.assertIn("This is body text.", html)
            self.assertIn(r"\begin{theorem}[Computable functions]", tex)
            self.assertIn('data-doc-name="Computable functions"', graph)
            self.assertIn('data-doc-name="unnamed"', graph)
            self.assertIn("An unnamed statement.", html)

    def test_annotated_formula_delimiters_do_not_capture_proof(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.lean"\n')
            (base / "main.lean").write_text(
                "/-! # Display Math -/\n"
                "/--\n"
                "@name Delimiter Regression\n"
                "@nl\n"
                "A theorem with a displayed formula.\n"
                "@formula\n"
                "$$x = y$$\n"
                "@proof\n"
                "Construct $R_T$, then use $x = y$.\n"
                "-/\n"
                "theorem delimiter_regression : True := by trivial\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = (base / "out/html/index.html").read_text()
            self.assertIn(
                'A theorem with a displayed formula. <div class=math>$$x = y$$</div> '
                '<em>Proof.</em> Construct',
                html,
            )
            self.assertIn(
                "<span class=statement-label>Theorem 1</span>"
                "<span class=statement-title> — Delimiter Regression</span>",
                html,
            )
            self.assertIn(
                '<em>Proof.</em> Construct <span class=math>$R_T$</span>, '
                'then use <span class=math>$x = y$</span>.',
                html,
            )
            self.assertNotIn('</div> $$', html)
            self.assertNotIn('</div> $<span class=math>', html)

    def test_annotated_proof_starts_on_new_line_without_formula(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.lean"\n')
            (base / "main.lean").write_text(
                "/-! # Proof Layout -/\n"
                "/--\n"
                "@nl\n"
                "A theorem without a displayed formula.\n"
                "@proof\n"
                "Its proof starts on the next line.\n"
                "-/\n"
                "theorem proof_layout : True := by trivial\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = (base / "out/html/index.html").read_text()
            self.assertIn(
                "A theorem without a displayed formula. <br> <em>Proof.</em> "
                "Its proof starts on the next line.",
                html,
            )

    def test_proof_preserves_lemma_and_type_overrides_statement_kind(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.lean"\nformat = "both"\n')
            (base / "main.lean").write_text(
                "/-! # Statement Types -/\n"
                "/-- @name Proven lemma\n@formula\n$$P$$\n@proof\nA proof. -/\n"
                "lemma proven_lemma : True := by trivial\n\n"
                "/-- @name Forced lemma\n@type lemma\n@proof\nAnother proof. -/\n"
                "theorem forced_lemma : True := by trivial\n\n"
                "/-- @name Forced theorem\n@type theorem\n@nl\nA statement. -/\n"
                "lemma forced_theorem : True := by trivial\n\n"
                "/-- @name Forced definition\n@type def\n@nl\nA definition.\n"
                "@proof\nIts derivation. -/\n"
                "theorem forced_def : True := by trivial\n\n"
                "/-- @name Forced corollary\n@type corollary\n@proof\nA proof. -/\n"
                "theorem forced_corollary : True := by trivial\n\n"
                "/-- @name Unknown declaration\n@proof\nA proof. -/\n"
                "axiom unknown_declaration : True\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = (base / "out/html/index.html").read_text()
            tex = (base / "out/tex/main.tex").read_text()
            graph = (base / "out/html/dependencies.html").read_text()
            for kind, number, title in (
                ("Lemma", 1, "Proven lemma"),
                ("Lemma", 2, "Forced lemma"),
                ("Theorem", 3, "Forced theorem"),
                ("Definition", 4, "Forced definition"),
                ("Corollary", 5, "Forced corollary"),
                ("Theorem", 6, "Unknown declaration"),
            ):
                self.assertIn(f"{kind} {number}</span><span class=statement-title> — {title}", html)
                self.assertIn(f"\\begin{{{kind.lower()}}}[{title}]", tex)
            self.assertIn("dependency-corollary", graph)
            self.assertIn("<text class=dependency-kind x=\"0\" y=\"17\">corollary</text>", graph)
            self.assertIn("<em>Proof.</em> Its derivation.", html)
            self.assertIn("\\begin{proof}\nIts derivation.", tex)
            self.assertNotIn("@type", html)

    def test_type_rejects_invalid_and_duplicate_values(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.lean"\n')
            source = base / "main.lean"
            for annotation, message in (
                ("@type proposition", "@type must be def, theorem, lemma, or corollary"),
                ("@type lemma\n@type theorem", "duplicate @type annotation"),
            ):
                source.write_text(f"/-! # Types -/\n/-- {annotation} -/\nlemma example : True := by trivial\n")
                result = run(cwd=base)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, result.stderr)

    def test_labels_and_refs_for_lean_declarations_and_headings(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.lean"\nformat = "both"\n')
            (base / "main.lean").write_text(
                "/-! # References\n"
                "Forward \\ref{TM.Tape.NextInput_wf}, \\cref{proof:next}, "
                "and \\ref{inline:short}.\n"
                "## Results\n"
                "\\label{sec:results}\n"
                "-/\n"
                "/--\n"
                "@name Well-Foundedness\n"
                "@nl\n"
                "A short theorem. \\label{inline:short}\n"
                "-/\n"
                "theorem TM.Tape.NextInput_wf : True := by trivial\n\n"
                "/--\n"
                "@label proof:next\n"
                "@nl\n"
                "Another theorem.\n"
                "-/\n"
                "theorem another : True := by trivial\n\n"
                "/-! See \\ref{sec:results}. -/\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertNotIn("warning:", result.stderr)
            index = (base / "out/html/index.html").read_text()
            section = (base / "out/html/section-001.html").read_text()
            self.assertIn('href="section-001.html#myne-target-2">1.1</a>', index)
            self.assertIn('href="section-001.html#myne-target-3">Theorem 1.2</a>', index)
            self.assertIn('href="section-001.html#myne-target-1">1</a>', section)
            self.assertIn('id="myne-target-2"', section)
            tex = (base / "out/tex/main.tex").read_text()
            self.assertIn(r"\label{TM.Tape.NextInput_wf}", tex)
            self.assertIn(r"\label{proof:next}", tex)
            self.assertIn(r"\usepackage{cleveref}", tex)

    def test_captured_block_references_any_declaration_name_with_warning(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.lean"\nformat = "both"\n')
            (base / "main.lean").write_text(
                "/-! # Captured References\n"
                "See \\ref{second}.\n"
                "-/\n"
                "/-!\n"
                "@name A captured pair\n"
                "@capture block\n"
                "@nl\n"
                "Two definitions.\n"
                "-/\n"
                "def first : Nat := 1\n\n"
                "def second : Nat := 2\n"
                "--myne:end\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("declaration inside a captured block", result.stderr)
            html = (base / "out/html/index.html").read_text()
            self.assertIn('href="index.html#myne-target-1">1</a>', html)
            tex = (base / "out/tex/main.tex").read_text()
            self.assertIn(r"\label{first}", tex)
            self.assertIn(r"\label{second}", tex)
            tex_only = run("-f", "tex", cwd=base)
            self.assertEqual(tex_only.returncode, 0, tex_only.stderr)
            self.assertIn("declaration inside a captured block", tex_only.stderr)

    def test_latex_section_label_and_forward_reference(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.tex"\nformat = "both"\n')
            (base / "main.tex").write_text(
                "\\documentclass{article}\n"
                "\\begin{document}\n"
                "See \\ref{sec:later} and \\cref{sec:later}.\n"
                "\\section{Later}\\label{sec:later}\n"
                "\\end{document}\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            index = (base / "out/html/index.html").read_text()
            self.assertIn('href="section-001.html#myne-target-1">1</a>', index)
            self.assertIn('href="section-001.html#myne-target-1">section 1</a>', index)
            tex = (base / "out/tex/main.tex").read_text()
            self.assertIn(r"\usepackage{cleveref}", tex)

    def test_cref_to_included_lean_declaration_loads_package_in_tex_root(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.tex"\nformat = "both"\n')
            (base / "main.tex").write_text(
                "\\documentclass{article}\n"
                "\\begin{document}\n"
                "See \\cref{included_result}.\n"
                "\\input{chapter.lean}\n"
                "\\end{document}\n"
            )
            (base / "chapter.lean").write_text(
                "/-- @nl\nAn included result.\n-/\n"
                "theorem included_result : True := by trivial\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = (base / "out/html/index.html").read_text()
            self.assertIn('href="index.html#myne-target-1">Theorem 1</a>', html)
            self.assertIn(r"\usepackage{cleveref}", (base / "out/tex/main.tex").read_text())
            self.assertIn(r"\label{included_result}",
                          (base / "out/tex/chapter.tex").read_text())

    def test_refs_in_page_and_block_titles_are_hyperlinks(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.lean"\nformat = "html"\n')
            (base / "main.lean").write_text(
                "/-! # References\n"
                "## Consequence of \\cref{late}\n"
                "-/\n"
                "/-- @name Earlier than \\ref{late}\n"
                "@nl\nThe first theorem.\n-/\n"
                "theorem early : True := by trivial\n\n"
                "/-- @label late\n@nl\nThe second theorem.\n-/\n"
                "theorem later : True := by trivial\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            section = (base / "out/html/section-001.html").read_text()
            self.assertIn(
                '<h1><span class=heading-number>1</span> Consequence of '
                '<a href="section-001.html#myne-target-3">Theorem 1.2</a></h1>',
                section,
            )
            self.assertIn(
                '<span class=statement-title> — Earlier than '
                '<a href="section-001.html#myne-target-3">1.2</a></span>',
                section,
            )
            self.assertNotIn("@@MYNE_REF_", section)

    def test_web_page_heading_and_dark_mode_options(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text(
                'root = "main.tex"\n'
                'darkModeToggle = true\n'
            )
            (base / "main.tex").write_text(
                "\\title{Configurable Web Output}\n"
                "\\chapter{Chapter One}\n"
                "Chapter introduction.\n"
                "\\section{Section One}\n"
                "Section content.\n"
                "\\subsection{Details}\n"
                "Detailed content.\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html_dir = base / "out/html"
            chapter = (html_dir / "chapter-001.html").read_text()
            section = (html_dir / "section-002.html").read_text()
            self.assertIn(
                'href="section-002.html"><span class=heading-number>1.1</span> Section One</a>',
                chapter,
            )
            self.assertIn("nav-depth-0 heading-chapter", chapter)
            self.assertIn("nav-depth-1 heading-section", chapter)
            self.assertIn(
                '<h2 id="page-heading-1"><span class=heading-number>1.1.1</span> Details</h2>',
                section,
            )
            self.assertIn('class=theme-toggle', section)
            self.assertIn("localStorage.getItem('myne-theme')", section)
            generated_css = (html_dir / "style.css").read_text()
            self.assertIn(":root[data-theme=dark]", generated_css)
            self.assertIn("appearance: none", generated_css)
            self.assertIn("min-width: max-content", generated_css)
            self.assertIn("env(safe-area-inset-right)", generated_css)
            self.assertIn("var(--switch-width) - var(--thumb-size)", generated_css)
            self.assertIn("localStorage.setItem('myne-theme',theme)",
                          (html_dir / "runtime.js").read_text())

            (base / "myne.toml").write_text(
                'root = "main.tex"\n'
                'outputDir = "chapter-out"\n'
                'pageHeading = "chapter"\n'
                'darkModeToggle = false\n'
                'tableOfContents = false\n'
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            chapter_dir = base / "chapter-out/html"
            chapter = (chapter_dir / "chapter-001.html").read_text()
            self.assertFalse(list(chapter_dir.glob("section-*.html")))
            self.assertIn(
                "<h2><span class=heading-number>1.1</span> Section One</h2>", chapter
            )
            self.assertIn(
                "<h3><span class=heading-number>1.1.1</span> Details</h3>", chapter
            )
            self.assertNotIn('class=theme-toggle', chapter)

    def test_binary_has_no_runtime_asset_dependency(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            binary = base / "myne"
            shutil.copy2(MYNE, binary)
            (base / "myne.toml").write_text('root = "doc.lean"\n')
            (base / "doc.lean").write_text("/-! # Standalone -/\n")
            result = subprocess.run([str(binary)], cwd=base, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertTrue((base / "out/html/katex/katex.min.js").is_file())
            self.assertTrue((base / "out/html/katex/fonts/KaTeX_Main-Regular.woff2").is_file())
            self.assertTrue((base / "out/html/style.css").is_file())
            self.assertTrue((base / "out/html/runtime.js").is_file())

    def test_serve_directory_from_repository_root(self) -> None:
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]
        proc = subprocess.Popen([str(MYNE), "-i", "examples/basic", "--serve",
                                 "--port", str(port)], cwd=REPO,
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            deadline = time.monotonic() + 5
            while True:
                try:
                    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=1)
                    conn.request("GET", "/")
                    response = conn.getresponse()
                    html = response.read().decode()
                    conn.close()
                    if response.status == 200:
                        break
                except OSError:
                    pass
                self.assertIsNone(proc.poll(), "server exited before listening")
                self.assertLess(time.monotonic(), deadline, "server did not start")
                time.sleep(0.1)
            self.assertIn("Basic Arithmetic Examples", html)
            # A browser can send several KiB of cookies, split across reads.
            with socket.create_connection(("127.0.0.1", port), timeout=2) as client:
                client.sendall(b"GET / HTTP/1.1\r\nHost: localhost\r\nCookie: preview=" +
                               b"x" * 3000 + b"\r\n\r")
                client.settimeout(0.1)
                with self.assertRaises(socket.timeout):
                    client.recv(1)
                client.settimeout(2)
                client.sendall(b"\n")
                with http.client.HTTPResponse(client) as response:
                    response.begin()
                    self.assertEqual(response.status, 200)
                    self.assertEqual(response.read().decode(), html)
        finally:
            proc.terminate()
            proc.wait(timeout=5)

    def test_serve_falls_back_when_port_is_occupied(self) -> None:
        with tempfile.TemporaryDirectory() as temp, socket.socket() as occupied:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.lean"\n')
            (base / "main.lean").write_text("/-! # Alternate port -/\n")
            occupied.bind(("127.0.0.1", 0))
            occupied.listen()
            requested = occupied.getsockname()[1]
            log = base / "serve.log"
            with log.open("w") as stderr:
                proc = subprocess.Popen([str(MYNE), "--serve", "--port", str(requested)],
                                        cwd=base, stdout=subprocess.DEVNULL, stderr=stderr)
                try:
                    deadline = time.monotonic() + 5
                    while True:
                        output = log.read_text()
                        match = re.search(r"serving http://127\.0\.0\.1:(\d+)/", output)
                        if match:
                            break
                        self.assertIsNone(proc.poll(), output)
                        self.assertLess(time.monotonic(), deadline, output)
                        time.sleep(0.1)
                    actual = int(match.group(1))
                    self.assertNotEqual(actual, requested)
                    self.assertIn(f"port {requested} unavailable", output)
                    conn = http.client.HTTPConnection("127.0.0.1", actual, timeout=1)
                    try:
                        conn.request("GET", "/")
                        response = conn.getresponse()
                        self.assertEqual(response.status, 200)
                        self.assertIn("Alternate port", response.read().decode())
                    finally:
                        conn.close()
                finally:
                    proc.terminate()
                    proc.wait(timeout=5)

    def test_watch_and_serve_refresh(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.lean"\n')
            source = base / "main.lean"
            source.write_text("/-! # Before -/\n")
            with socket.socket() as sock:
                sock.bind(("127.0.0.1", 0))
                port = sock.getsockname()[1]
            proc = subprocess.Popen([str(MYNE), "--serve", "--port", str(port)],
                                    cwd=base, stdout=subprocess.DEVNULL,
                                    stderr=subprocess.DEVNULL)
            # Reuse the client so it relies on Myne to signal when to reconnect.
            conn = http.client.HTTPConnection("127.0.0.1", port, timeout=1)
            try:
                def get(path: str) -> tuple[int, str]:
                    conn.request("GET", path)
                    response = conn.getresponse()
                    data = response.read().decode()
                    self.assertEqual(response.getheader("Connection"), "close", path)
                    return response.status, data

                deadline = time.monotonic() + 5
                while True:
                    try:
                        status, before = get("/__myne_epoch")
                        if status == 200:
                            break
                    except OSError:
                        conn.close()
                    self.assertLess(time.monotonic(), deadline, "server did not start")
                    time.sleep(0.1)
                self.assertIn("Before", get("/")[1])
                self.assertEqual(get("/missing.html"), (404, ""))
                source.write_text("/-! # After -/\n")
                deadline = time.monotonic() + 5
                while get("/__myne_epoch")[1] == before:
                    self.assertLess(time.monotonic(), deadline, "watch did not rebuild")
                    time.sleep(0.1)
                self.assertIn("After", get("/")[1])
                source.write_text("/-! # Broken \\input{missing} -/\n")
                time.sleep(1)
                self.assertIn("After", get("/")[1])
            finally:
                conn.close()
                proc.terminate()
                proc.wait(timeout=5)


if __name__ == "__main__":
    unittest.main()
