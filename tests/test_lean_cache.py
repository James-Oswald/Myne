"""Real Lake/Lean integration checks for worker reuse and cache invalidation."""
from contextlib import contextmanager
from pathlib import Path
import os
import re
import shutil
import subprocess
import tempfile
import time
import unittest
from unittest.mock import patch

from test_myne import MYNE, run


@unittest.skipUnless(shutil.which("lake") and shutil.which("lean"), "Lake and Lean are required")
class LeanCacheTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        (self.root / "lakefile.toml").write_text('name = "Fixture"\n[[lean_lib]]\nname = "Shared"\n')
        subprocess.run(["lake", "update"], cwd=self.root, capture_output=True, check=True)
        (self.root / "myne.toml").write_text('root = "doc.tex"\n')
        (self.root / "doc.tex").write_text('\\input{A.lean}\n\\input{B.lean}\n')
        self.source("A")
        self.source("B")

    def source(self, name, imports="", value="1"):
        (self.root / f"{name}.lean").write_text(
            imports + f'/-- Documented value. -/\ndef value{name} := {value}\n'
            + '#eval do\n  IO.FS.withFile "passes.log" .append fun h => do\n    '
            + f'h.putStrLn s!"{name} {{← IO.Process.getPID}}"\n'
        )

    def passes(self):
        return [line.split() for line in (self.root / "passes.log").read_text().splitlines()]

    def analysis(self, *args):
        result = run("--lean-analysis", *args, cwd=self.root)
        self.assertEqual(result.returncode, 0, result.stderr)
        return result.stderr

    def test_no_cache_bypasses_reads_and_writes(self):
        cache = self.root / "out/.myne-analysis"
        self.analysis("--no-cache")
        self.assertFalse(cache.exists())

        self.analysis()
        entries = {p: p.stat().st_mtime_ns for p in cache.iterdir()}
        self.assertTrue(entries)
        self.analysis("--no-cache")
        self.assertCountEqual([name for name, _ in self.passes()], ["A", "B"] * 3)
        self.assertEqual({p: p.stat().st_mtime_ns for p in cache.iterdir()}, entries)
        self.assertIn("reused Lean analysis for 2/2 files", self.analysis())

    @contextmanager
    def watch_file(self, source, *flags):
        (self.root / "doc.tex").write_text("\\input{A.lean}\n")
        path = self.root / "A.lean"
        path.write_bytes(source.encode())
        log = self.root / "analysis.log"
        with log.open("w") as stderr:
            proc = subprocess.Popen([str(MYNE), "-w", "-a", *flags], cwd=self.root,
                                    stdout=subprocess.DEVNULL, stderr=stderr)
            offset = 0

            def rebuild(text=None, expect_error=False):
                nonlocal offset
                if text is not None:
                    path.write_bytes(text.encode())
                deadline = time.monotonic() + 40
                while True:
                    output = log.read_text()
                    batch = output[offset:]
                    if "myne: built " in batch or "build failed" in batch:
                        self.assertEqual("build failed" in batch, expect_error, batch)
                        offset = len(output)
                        return batch
                    self.assertIsNone(proc.poll(), output)
                    self.assertLess(time.monotonic(), deadline, output)
                    time.sleep(0.05)

            try:
                yield rebuild
            finally:
                proc.terminate()
                proc.wait(timeout=5)

    def test_watch_reuses_later_hovers_without_stale_offsets_or_ids(self):
        source = (
            "/-- First. -/\ntheorem first (α : Prop) (h : α) : α := by\n  exact h\n"
            "/-- Use first. -/\ntheorem second (α : Prop) (h : α) : α ∧ α := by\n"
            "  constructor\n  · exact first α h\n  · exact h\n"
            "/-- Use second. -/\ntheorem third (h : True) : True := (second True h).left\n"
        ).replace("\n", "\r\n")
        out = self.root / "out/html"

        def pages(folder):
            return {p.name: p.read_bytes() for p in folder.glob("*.html")}

        with self.watch_file(source) as rebuild:
            first = rebuild()
            self.assertNotIn("reused", first)
            self.assertIn("data-lean-goal-hints", (out / "index.html").read_text())
            original = pages(out)
            # The first command changed. Only later declarations can hit.
            edited = source.replace("  exact h", "  skip\r\n  exact h", 1)
            after = rebuild(edited)
            self.assertRegex(after, r"reused [1-9]\d* Lean hover targets")
            self.assertNotEqual(pages(out), original)
            self.analysis("-j", "1", "-n", "-o", str(self.root / "out/clean"))
            self.assertEqual(pages(out), pages(self.root / "out/clean/html"))
            self.assertIn("reused", rebuild(source))
            self.assertEqual(pages(out), original)
            rebuild(source.replace("exact h", "exact missing", 1), expect_error=True)
            self.assertEqual(pages(out), original)
            rebuild(edited)
            self.assertEqual(pages(out), pages(self.root / "out/clean/html"))

    def test_watch_snapshots_respect_context_and_no_cache(self):
        source = (
            '#eval IO.FS.withFile "marker.log" .append fun h => h.putStrLn "ran"\n'
            '/-- Variable type. -/\ndef baseValue := 1\n'
            '/-- Use the definition. -/\ndef dependent := baseValue\n'
            '/-- Last. -/\ntheorem last : True := by trivial\n'
        )
        marker = self.root / "marker.log"
        edited = source.replace("by trivial", "by exact True.intro")
        with self.watch_file(source) as rebuild:
            rebuild()
            self.assertIn("reused", rebuild(edited))
            self.assertEqual(marker.read_text().splitlines(), ["ran"])
            rebuild(edited.replace("baseValue := 1", "baseValue := true"))
            html = (self.root / "out/html/index.html").read_bytes()
            self.assertIn(b'data-lean-type="Bool"', html)
            self.analysis("-j", "1", "-n", "-o", str(self.root / "out/clean"))
            self.assertEqual(html, (self.root / "out/clean/html/index.html").read_bytes())
        marker.unlink()
        with self.watch_file(source, "-n") as rebuild:
            self.assertNotIn("reused", rebuild())
            self.assertNotIn("reused", rebuild(edited))
            self.assertEqual(marker.read_text().splitlines(), ["ran", "ran"])

    def test_crlf_import_edit_invalidates_snapshots(self):
        # Lean's parser offsets refer to the LF-normalized file. Slicing the
        # original bytes would miss the changed part of these import names.
        source = "-- header\r\n" * 24 + (
            "import Init.Data.Nat.Basic\r\n"
            '#eval IO.FS.withFile "marker.log" .append fun h => h.putStrLn "ran"\r\n'
            "/-- A. -/\ndef a := 1\r\n"
            "/-- B. -/\ndef b := a\r\n"
            "/-- C. -/\ndef c := b\r\n"
        )
        with self.watch_file(source, "-j", "1") as rebuild:
            rebuild()
            changed = rebuild(source.replace("Nat.Basic", "Int.Basic"))
            self.assertNotIn("reused", changed)
            self.assertEqual((self.root / "marker.log").read_text().splitlines(), ["ran", "ran"])

    def test_watch_keeps_primary_worker_and_skips_unchanged_files(self):
        # Count Lake launches independently of the checked-source side effects.
        launches = self.root / "lake.log"
        if os.name != "nt":
            shim = self.root / "tools" / "lake"
            shim.parent.mkdir()
            shim.write_text('#!/bin/sh\necho run >> "$TEST_LAKE_LOG"\nexec "$TEST_LAKE" "$@"\n')
            shim.chmod(0o755)
            env = patch.dict(os.environ, PATH=str(shim.parent) + os.pathsep + os.environ["PATH"],
                             TEST_LAKE=shutil.which("lake"), TEST_LAKE_LOG=str(launches))
            env.start()
            self.addCleanup(env.stop)
        log = self.root / "watch.log"
        with log.open("w") as stderr:
            proc = subprocess.Popen([str(MYNE), "--watch", "--lean-analysis"], cwd=self.root,
                                    stdout=subprocess.DEVNULL, stderr=stderr)
            def wait_build(count):
                deadline = time.monotonic() + 30
                while log.read_text().count("myne: built ") < count:
                    self.assertIsNone(proc.poll(), log.read_text())
                    self.assertLess(time.monotonic(), deadline, log.read_text())
                    time.sleep(0.1)
            try:
                wait_build(1)
                ignored = self.root / ".lake/packages/unused"
                ignored.mkdir(parents=True)
                (ignored / "notes.lean").write_text("-- dependency checkout")
                time.sleep(1.2)
                self.assertEqual(log.read_text().count("myne: built "), 1, log.read_text())
                (self.root / "preview.css").write_text("body {}")
                wait_build(2)
                self.assertEqual(len(self.passes()), 2)
                self.source("B", value="2")
                wait_build(3)
                calls = self.passes()
                initial = dict(calls[:2])
                self.assertEqual(set(initial), {"A", "B"})
                self.assertNotEqual(initial["A"], initial["B"])
                self.assertEqual(calls[2:], [["B", initial["A"]]])
            finally:
                proc.terminate()
                proc.wait(timeout=5)
        self.assertIn("reused Lean analysis for 2/2 files", self.analysis())
        self.assertEqual(self.passes(), calls)
        if os.name != "nt":
            self.assertEqual(launches.read_text().splitlines(), ["run", "run"])

    def test_imported_hover_docs_and_capture_body_on_cache_hit(self):
        (self.root / "Shared.lean").write_text(
            "/-!\n@name Arithmetic\n@capture block\n@nl Shared numbers.\n@formula 1 + 1 = 2\n-/\n"
            "/-- An imported comment. See [the manual](lean-manual://section/recursors). -/\n"
            "def described := 1\n"
            "def grouped := 2\n--myne:end\n"
        )
        subprocess.run(["lake", "build", "Shared"], cwd=self.root, check=True, capture_output=True)
        self.source("A", imports="import Shared\n", value="described + grouped")
        (self.root / "doc.tex").write_text(
            "\\section{Uses}\n\\input{A.lean}\n\\section{Source}\n\\input{Shared.lean}\n"
        )
        with patch.dict(os.environ, LEAN_MANUAL_ROOT="https://example.org/manual"):
            self.analysis()
            self.assertIn("reused Lean analysis for 2/2 files", self.analysis())
        html = self.root / "out/html"
        uses = (html / "section-001.html").read_text()
        self.assertIn("An imported comment.", uses)
        self.assertRegex(uses, r'<a href="https://example\.org/manual/[^"]+&amp;name=recursors">'
                               r'the manual</a>')
        self.assertIn('<strong class=lean-doc-title>Arithmetic</strong>Shared numbers.', uses)
        self.assertIn('<div class=math>$$1 + 1 = 2$$</div>', uses)
        source = (html / "section-002.html").read_text()
        for name in ("described", "grouped"):
            link = re.search(r'data-lean-def="section-002.html#([^"]+)"[^>]*>' + name + '</span>', uses)
            self.assertIsNotNone(link, name)
            self.assertRegex(source, r'id="' + link[1] + r'"[^>]*>' + name + '</span>')
        with patch.dict(os.environ, LEAN_MANUAL_ROOT="https://example.org/other"):
            self.analysis()
            self.assertIn('href="https://example.org/other/', (html / "section-001.html").read_text())

        # Even a dependencies-only appendix supplies the module name needed for
        # capture documentation and links from the main text.
        (self.root / "doc.tex").write_text(
            "\\section{Uses}\n\\input{A.lean}\n\\appendix\n\\input{Shared.lean}\n"
        )
        log = self.analysis("-n")
        self.assertNotRegex(log, r"Lean hovers .*: Shared\.lean")
        uses = (html / "section-001.html").read_text()
        self.assertIn('<strong class=lean-doc-title>Arithmetic</strong>Shared numbers.', uses)
        link = re.search(r'data-lean-def="([^"#]+)#([^"]+)"[^>]*>grouped</span>', uses)
        self.assertIsNotNone(link)
        appendix = (html / link[1]).read_text()
        self.assertIn(f'id="{link[2]}"', appendix)
        self.assertNotIn("data-lean-type", appendix)

    def test_imported_class_links_use_lake_source_root(self):
        (self.root / "lakefile.toml").write_text(
            'name = "Fixture"\n[[lean_lib]]\nname = "Shared"\nsrcDir = "src"\n'
        )
        classes = self.root / "src/Shared/Classes.lean"
        classes.parent.mkdir(parents=True)
        classes.write_text(
            "/-- Programs. -/\nclass TM.ProgrammingSystem (M : Type) where\n  code : M\n"
            "namespace TM\n/-- Universal machines. -/\n"
            "class Universal (M : Type) [ProgrammingSystem M] : Prop where\n  complete : True\n"
            "end TM\n"
        )
        subprocess.run(["lake", "build", "Shared.Classes"], cwd=self.root, check=True, capture_output=True)
        (self.root / "A.lean").write_text(
            "import Shared.Classes\nnamespace TM\n/-- Complexity. -/\n"
            "def complexity (M : Type) [ProgrammingSystem M] [Universal M] := 0\nend TM\n"
        )
        (self.root / "doc.tex").write_text(
            "\\section{Classes}\n\\input{src/Shared/Classes.lean}\n\\section{Uses}\n\\input{A.lean}\n"
        )
        html = self.root / "out/html"
        self.analysis()
        for flags in [(), ("--no-cache",)]:
            log = self.analysis(*flags)
            if not flags:
                self.assertIn("reused Lean analysis for 2/2 files", log)
            source = (html / "section-001.html").read_text()
            uses = (html / "section-002.html").read_text()
            for name in ("ProgrammingSystem", "Universal"):
                link = re.search(r'data-lean-def="section-001.html#([^"]+)"[^>]*>' + name + '</span>', uses)
                self.assertIsNotNone(link, name)
                self.assertRegex(source, r'id="' + link[1] + r'"[^>]*>(?:TM\.)?' + name + '</span>')

    def test_import_rebuild_invalidates_only_its_consumer(self):
        self.source("A", imports="import Shared\n", value="sharedValue")
        def build_shared(value):
            (self.root / "Shared.lean").write_text(f"def sharedValue := {value}\n")
            p = subprocess.run(["lake", "build", "Shared"], cwd=self.root,
                               capture_output=True, text=True)
            self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        build_shared("1")
        self.analysis()
        build_shared("true")
        self.assertIn("reused Lean analysis for 1/2 files", self.analysis())
        self.assertCountEqual([name for name, _ in self.passes()[:2]], ["A", "B"])
        self.assertEqual([name for name, _ in self.passes()[2:]], ["A"])
        self.assertIn('data-lean-type="Bool"', (self.root / "out/html/index.html").read_text())

    @unittest.skipUnless(shutil.which("git"), "Git is required for a pinned Lake dependency")
    def test_git_package_uses_lock_revision(self):
        with tempfile.TemporaryDirectory() as tmp:
            upstream = Path(tmp)
            def cmd(*args, cwd=self.root):
                p = subprocess.run(args, cwd=cwd, capture_output=True, text=True)
                self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
                return p.stdout.strip()
            cmd("git", "init", "-q", cwd=upstream)
            (upstream / "lakefile.toml").write_text('name = "Locked"\n[[lean_lib]]\nname = "Locked"\n')
            branch = cmd("git", "symbolic-ref", "--short", "HEAD", cwd=upstream)
            (self.root / "lakefile.toml").write_text(
                f'name = "Fixture"\n[[require]]\nname = "Locked"\ngit = "{upstream.as_uri()}"\nrev = "{branch}"\n')
            self.source("A", imports="import Locked\n", value="lockedValue")
            for value in ("1", "true"):
                (upstream / "Locked.lean").write_text(f"def lockedValue := {value}\n")
                cmd("git", "add", ".", cwd=upstream)
                cmd("git", "-c", "user.name=Fixture", "-c", "user.email=fixture@example.com",
                    "-c", "commit.gpgsign=false", "commit", "-qm", "fixture", cwd=upstream)
                cmd("lake", "update")
                cmd("lake", "build", "Locked")
                self.analysis()
                page = (self.root / "out/html/index.html").read_text()
                expected = "Nat" if value == "1" else "Bool"
                self.assertIn(f'data-lean-type="{expected}"', page)
                obj = next((self.root / ".lake/packages/Locked").rglob("Locked.olean"))
                obj.touch()
                self.assertIn("reused Lean analysis for 2/2 files", self.analysis())

            self.assertCountEqual([name for name, _ in self.passes()], ["A", "B", "A", "B"])

    def test_chapters_with_matching_headers_have_separate_declarations(self):
        for name, value in (("A", "1"), ("B", "true")):
            (self.root / f"{name}.lean").write_text(f"/-- Documented value. -/\ndef sharedName := {value}\n")
        self.analysis("--lean-workers", "1")
        page = (self.root / "out/html/index.html").read_text()
        self.assertIn('data-lean-type="Nat"', page)
        self.assertIn('data-lean-type="Bool"', page)

    def test_watch_reloads_compiled_local_import_without_a_source_edit(self):
        self.source("B", imports="import Shared\n", value="sharedValue")
        def compile_shared(value):
            (self.root / "Shared.lean").write_text(f"def sharedValue := {value}\n")
            result = subprocess.run(["lake", "build", "Shared"], cwd=self.root, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
        compile_shared("true")
        obj = next((self.root / ".lake/build").rglob("Shared.olean"))
        replacement = obj.read_bytes()
        compile_shared("1")
        log = self.root / "watch.log"
        page = self.root / "out/html/index.html"
        with log.open("w") as stderr:
            proc = subprocess.Popen([str(MYNE), "--watch", "--lean-analysis"], cwd=self.root,
                                    stdout=subprocess.DEVNULL, stderr=stderr)
            try:
                def await_page(text):
                    deadline = time.monotonic() + 30
                    while not page.exists() or text not in page.read_text():
                        self.assertIsNone(proc.poll(), log.read_text())
                        self.assertLess(time.monotonic(), deadline, log.read_text())
                        time.sleep(0.1)
                await_page('data-lean-type="Nat"')
                obj.write_bytes(replacement)
                await_page('data-lean-type="Bool"')
                self.assertCountEqual([name for name, _ in self.passes()[:2]], ["A", "B"])
                self.assertEqual([name for name, _ in self.passes()[2:]], ["B"])
            finally:
                proc.terminate()
                proc.wait(timeout=5)

    def test_parallel_workers_overlap_and_match_serial_output(self):
        names = ["A", "B", "C", "D"]
        (self.root / "doc.tex").write_text("".join(f"\\input{{{n}.lean}}\n" for n in names))
        for name in names:
            self.source(name)
        # A waits for B only on the parallel run. A serial scheduler cannot
        # pass this check merely by launching two processes one after another.
        a = self.root / "A.lean"
        a.write_text(a.read_text() + """#eval show IO Unit from do
  if ← System.FilePath.pathExists "parallel" then
    for _ in [0:300] do
      if ← System.FilePath.pathExists "B.ready" then return
      IO.sleep 50
    throw (IO.userError "B did not run while A was being checked")
""")
        b = self.root / "B.lean"
        b.write_text(b.read_text() + '#eval IO.FS.writeFile "B.ready" "yes"\n')
        self.analysis("-j", "1", "-n")
        serial = self.passes()
        self.assertEqual([name for name, _ in serial], names)
        self.assertEqual(len({pid for _, pid in serial}), 1)
        out = self.root / "out/html"
        def pages():
            return {p.name: p.read_bytes() for p in out.glob("*.html")}
        expected = pages()
        (self.root / "B.ready").unlink()
        (self.root / "parallel").touch()
        self.analysis()
        parallel = self.passes()[len(names):]
        self.assertCountEqual([name for name, _ in parallel], names)
        self.assertEqual(len({pid for _, pid in parallel}), 2)
        self.assertEqual(pages(), expected)
        self.assertIn("reused Lean analysis for 4/4 files", self.analysis("--lean-workers", "1"))

    def test_first_lake_manifest_is_shared_by_all_cache_entries(self):
        self.source("C")
        (self.root / "doc.tex").write_text("\\input{A.lean}\n\\input{B.lean}\n\\input{C.lean}\n")
        (self.root / "lake-manifest.json").unlink()
        self.analysis()
        self.assertTrue((self.root / "lake-manifest.json").is_file())
        self.assertEqual(len({pid for _, pid in self.passes()}), 2)
        self.assertIn("reused Lean analysis for 3/3 files", self.analysis())
        self.assertEqual(len(self.passes()), 3)

    def test_failed_parallel_file_can_be_retried_alone(self):
        self.analysis()
        html = self.root / "out/html/index.html"
        good = html.read_bytes()
        self.source("A", value="true")
        self.source("B", value="doesNotExist")
        result = run("--lean-analysis", cwd=self.root)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Lean elaboration failed for B.lean", result.stderr)
        self.assertEqual(html.read_bytes(), good)
        self.source("B", value="3")
        self.assertIn("reused Lean analysis for 1/2 files", self.analysis())
        self.assertIn('data-lean-type="Bool"', html.read_text())
