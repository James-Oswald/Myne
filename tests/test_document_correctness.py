"""Regression checks for manifest, document scanning and live preview behavior."""
from __future__ import annotations

import http.client
from pathlib import Path
import socket
import subprocess
import tempfile
import time
import unittest

from test_myne import MYNE, run


class DocumentCorrectnessTests(unittest.TestCase):
    def test_help_lists_short_options_without_a_project(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            short_help = run("-h", cwd=base)
            self.assertEqual(short_help.returncode, 0, short_help.stderr)
            self.assertEqual(short_help.stdout, run("--help", cwd=base).stdout)
            self.assertEqual(short_help.stdout, run("-c", "-h", cwd=base).stdout)
            self.assertIn("-S, --serve", short_help.stdout)
            self.assertIn("-a, --lean-analysis", short_help.stdout)
            self.assertIn("-A, --full-analysis", short_help.stdout)
            for level in range(4):
                self.assertIn(f"-a{level}", short_help.stdout)

    def test_short_and_long_config_allow_manifest_overrides(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "draft.toml").write_text('root = "main.lean"\nformat = "tex"\n')
            (base / "main.lean").write_text("/-! # Draft -/\n")
            for flag in ("-c", "--config"):
                with self.subTest(flag=flag):
                    result = run("-f", "html", flag, "draft.toml", "-o", "preview", cwd=base)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertIn("Draft", (base / "preview/html/index.html").read_text())
                    self.assertFalse((base / "preview/tex").exists())

    def test_invalid_short_options(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            for flag in ("-c", "-p", "-j", "-z"):
                with self.subTest(flag=flag):
                    result = run(flag, cwd=base)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("unknown or incomplete option " + flag, result.stderr)
            self.assertIn("invalid port", run("-p", "0", cwd=base).stderr)
            self.assertIn("must be 1 or 2", run("-j", "3", cwd=base).stderr)
            for flag in ("-a4", "-a-1", "-a10", "-a2x", "--lean-analysis=", "--lean-analysis=full"):
                with self.subTest(flag=flag):
                    self.assertIn("--lean-analysis must be 0, 1, 2 or 3", run(flag, cwd=base).stderr)

    def test_source_only_level_overrides_project_analysis(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "main.lean").write_text("/-- Draft. -/\ntheorem draft : True := missingProof\n")
            config = base / "myne.toml"
            manifest = ('root = "main.lean"\n[web]\nleanHover = true\nformulaHover = true\n'
                        'dependencyGraph = "elaborated"\n')
            for level, flags in ((0, ()), (3, ("-a0",)), (1, ("-H", "-a0", "-d", "-r", "2")),
                                 (2, ("-A", "--lean-analysis=0"))):
                with self.subTest(level=level, flags=flags):
                    config.write_text(manifest + f"analysisLevel = {level}\n")
                    result = run(*flags, cwd=base)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertNotIn("Lean analysis", result.stderr)
                    self.assertFalse((base / "out/.myne-analysis").exists())
                    html = base / "out/html"
                    self.assertNotIn("data-lean-", (html / "index.html").read_text())
                    self.assertNotIn("This graph uses Lean's elaborated types",
                                     (html / "dependencies.html").read_text())
            config.write_text(manifest + "analysisLevel = 4\n")
            self.assertIn("analysisLevel must be 0, 1, 2 or 3", run(cwd=base).stderr)

    def test_manifest_comments_and_quoted_hashes(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text(
                'root = "main.lean" # document\n'
                'format = "html"\n'
                'outputDir = "draft#1" # generated\n'
                '[web] # Web options\n'
                'darkModeToggle = false # no switch\n'
                '[web.references] # References options\n'
                'publicationVenue = false # concise\n'
                'etAlAfter = 4 # author list\n'
            )
            (base / "main.lean").write_text("/-! # Title -/\n")
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            page = (base / "draft#1/html/index.html").read_text()
            self.assertIn("Title", page)
            self.assertNotIn('localStorage.getItem(\'myne-theme\')', page)

    def test_only_lean_document_comments_are_rendered_and_scanned(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.lean"\nformat = "both"\n')
            (base / "main.lean").write_text(
                r'def exampleCommand := "\\input{not-a-file.lean}"' + "\n"
                r'def exampleBib := "\\bibliography{not-a-file}"' + "\n"
                r'def exampleText := "/-! Not document prose -/"' + "\n"
                "def exampleQuote : Char := '\"'\n"
                'def rawText := r#"A quote " and /-! Raw string text -/"#\n'
                "/- Ordinary comment\n"
                "/-! Nested comment text -/\n"
                "--myne:appendix_start Hidden appendix\n"
                "-/\n"
                "-- /-! Line comment text -/\n"
                "/-! # Visible title\n\\input{chapter.lean}\n-/\n"
            )
            (base / "chapter.lean").write_text("/-! ## Visible chapter -/\n")
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            html = "\n".join(p.read_text() for p in (base / "out/html").glob("*.html"))
            tex = (base / "out/tex/main.tex").read_text()
            self.assertIn("Visible title", html)
            self.assertIn("Visible chapter", html)
            self.assertIn("Visible title", tex)
            for hidden in ("Not document prose", "Raw string text", "Nested comment text",
                           "Line comment text", "Hidden appendix"):
                self.assertNotIn(hidden, html)
                self.assertNotIn(hidden, tex)

    def test_commented_tex_bibliography_is_not_loaded(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.tex"\nformat = "both"\n')
            (base / "main.tex").write_text(
                "\\documentclass{article}\n\\begin{document}\n"
                "% \\bibliography{draft}\n"
                "Visible document.\n\\end{document}\n"
            )
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("Visible document.", (base / "out/html/index.html").read_text())
            self.assertIn(r"% \bibliography{draft}", (base / "out/tex/main.tex").read_text())

    def test_nested_lean_root_resolves_manifest_bibliography(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "src").mkdir()
            (base / "myne.toml").write_text(
                'root = "src/main.lean"\nformat = "both"\nbibliography = ["refs.bib"]\n'
            )
            (base / "src/main.lean").write_text(
                "/-! # Title\n% \\bibliography{draft}\nSee \\cite{sample}.\n-/\n"
            )
            (base / "refs.bib").write_text("@article{sample, title={Sample Paper}}\n")
            result = run(cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn(r"\bibliography{refs}", (base / "out/tex/src/main.tex").read_text())
            self.assertTrue((base / "out/tex/refs.bib").is_file())

    def test_invalid_root_and_cli_port_are_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "main.lean").mkdir()
            (base / "myne.toml").write_text('root = "main.lean"\n')
            bad_root = run(cwd=base)
            self.assertNotEqual(bad_root.returncode, 0)
            self.assertIn("cannot read main.lean", bad_root.stderr)
            (base / "main.lean").rmdir()
            (base / "main.lean").write_text("/-! # Title -/\n")
            for port in ("8000junk", "0", "65536", "99999999999999999999"):
                with self.subTest(port=port):
                    result = run("--port", port, cwd=base)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("invalid port", result.stderr)
            incomplete = run("--config", cwd=base)
            self.assertNotEqual(incomplete.returncode, 0)
            (base / "notes.txt").write_text("Some notes")
            invalid_format = run("-i", "notes.txt", cwd=base)
            self.assertNotEqual(invalid_format.returncode, 0)
            self.assertIn(".lean or .tex", invalid_format.stderr)

    def test_assets_are_preserved_in_each_requested_format(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "main.lean"\nformat = "both"\n')
            (base / "main.lean").write_text("/-! # Example -/\n")
            assets = base / "figures"
            assets.mkdir()
            data = b"<svg xmlns='http://www.w3.org/2000/svg'/>"
            (assets / "drawing.svg").write_bytes(data)
            dependency = base / ".lake/packages/mathlib/figures"
            dependency.mkdir(parents=True)
            (dependency / "dependency-only.svg").write_bytes(data)
            for mode, expected in (("both", ("html", "tex")), ("html", ("html",)), ("tex", ("tex",))):
                result = run("-f", mode, "-o", mode + "-output", cwd=base)
                self.assertEqual(result.returncode, 0, result.stderr)
                for fmt in expected:
                    published = base / (mode + "-output") / fmt
                    self.assertEqual((published / "figures/drawing.svg").read_bytes(), data)
                    self.assertFalse((published / ".lake").exists())
                self.assertFalse((base / (mode + "-output") / ".myne-stage").exists())

    def test_watch_and_assets_do_not_skip_output_prefix_siblings(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text(
                'root = "main.lean"\nformat = "html"\noutputDir = "./out/"\n'
            )
            (base / "outlines").mkdir()
            source = base / "outlines/figure.svg"
            source.write_text('<svg xmlns="http://www.w3.org/2000/svg"><title>Before</title></svg>')
            (base / "main.lean").write_text(
                "/-! # Preview\n\\includegraphics{outlines/figure.svg}\n-/\n"
            )
            with socket.socket() as sock:
                sock.bind(("127.0.0.1", 0))
                port = sock.getsockname()[1]
            proc = subprocess.Popen(
                [str(MYNE), "-S", "-p", str(port)], cwd=base,
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            )
            try:
                def get(path: str) -> tuple[int, str]:
                    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=1)
                    try:
                        conn.request("GET", path)
                        response = conn.getresponse()
                        return response.status, response.read().decode()
                    finally:
                        conn.close()

                def wait_for(path: str, text: str) -> None:
                    deadline = time.monotonic() + 5
                    while time.monotonic() < deadline:
                        try:
                            status, body = get(path)
                            if status == 200 and text in body:
                                return
                        except OSError:
                            pass
                        self.assertIsNone(proc.poll())
                        time.sleep(0.1)
                    self.fail(f"preview did not serve {text!r} at {path}")

                wait_for("/outlines/figure.svg", "Before")
                self.assertTrue((base / "out/html/outlines/figure.svg").is_file())
                source.write_text('<svg xmlns="http://www.w3.org/2000/svg"><title>After</title></svg>')
                wait_for("/outlines/figure.svg", "After")
            finally:
                proc.terminate()
                proc.wait(timeout=5)


if __name__ == "__main__":
    unittest.main()
