"""A worker lifetime change must not change full analysis output."""
from pathlib import Path
import shutil
import tempfile
import unittest

from test_myne import run


@unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
class FreshWorkerTests(unittest.TestCase):
    def test_fresh_worker_per_file(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            (base / "myne.toml").write_text('root = "doc.tex"\n')
            (base / "doc.tex").write_text("\\input{A.lean}\n\\input{B.lean}\n")
            for name in ("A", "B"):
                (base / f"{name}.lean").write_text(
                    f"/-- Proof {name}. -/\ntheorem proof{name} : True := by trivial\n"
                    '#eval do\n  IO.FS.withFile "passes.log" .append fun h => do\n    '
                    + f'h.putStrLn s!"{name} {{← IO.Process.getPID}}"\n')
            def pids():
                return {line.split()[1] for line in (base / "passes.log").read_text().splitlines()}
            result = run("-A", "-j", "1", "--no-cache", "-o", "normal", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(len(pids()), 1)
            (base / "passes.log").unlink()
            result = run("-A", "-j", "1", "--fresh-lean-workers", "--no-cache", "-o", "fresh", cwd=base)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(len(pids()), 2)
            normal, fresh = base / "normal/html", base / "fresh/html"
            self.assertTrue((normal / "index.html").is_file())
            normal_files = {p.relative_to(normal): p.read_bytes() for p in normal.rglob("*") if p.is_file()}
            fresh_files = {p.relative_to(fresh): p.read_bytes() for p in fresh.rglob("*") if p.is_file()}
            self.assertEqual(normal_files, fresh_files)
            self.assertNotEqual(run("-A", "--fresh-lean-workers", cwd=base).returncode, 0)
            self.assertNotEqual(run("-A", "-j", "1", "--fresh-lean-workers", "--watch", cwd=base).returncode, 0)
