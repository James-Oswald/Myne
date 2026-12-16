"""Exercise release metadata in a disposable checkout, without GitHub access."""
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

from tools.embed_katex import PACKAGE_SHA256, URL
from tools.release import TARGETS, archive_name


ROOT = Path(__file__).resolve().parents[1]


class ReleaseTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.dist = self.root / "out/dist"
        self.dist.mkdir(parents=True)
        self.formula = self.root / "Formula/myne.rb"
        self.docs = self.root / "docs/downloads.md"
        for file in (self.formula, self.docs):
            file.parent.mkdir()
            shutil.copyfile(ROOT / file.relative_to(self.root), file)
        for target in TARGETS:
            (self.dist / archive_name(target)).write_bytes(target.encode())

    def prepare(self, tag):
        return subprocess.run([sys.executable, ROOT / "tools/release.py", "prepare", tag],
                              cwd=self.root, capture_output=True, text=True)

    def test_tap_and_downloads_follow_checksums(self):
        # Two updates exercise both the initial HEAD-only and stable tap.
        for tag in ("v999.0.0", "v999.0.1"):
            result = self.prepare(tag)
            self.assertEqual(result.returncode, 0, result.stderr)
            formula = self.formula.read_text()
            docs = self.docs.read_text()
            self.assertIn(URL, formula)
            self.assertIn(PACKAGE_SHA256, formula)
            self.assertIn("brew install james-oswald/myne/myne", docs)
            self.assertNotIn("brew install --HEAD", docs)
            sums = (self.dist / "SHA256SUMS").read_text().splitlines()
            self.assertEqual(len(sums), 5)
            for target in TARGETS:
                name = archive_name(target)
                url = f"/releases/download/{tag}/{name}"
                digest = hashlib.sha256(target.encode()).hexdigest()
                self.assertIn(f"{digest}  {name}", sums)
                self.assertEqual(docs.count(url), 1)
                self.assertEqual(url in formula, not name.endswith(".zip"))
                self.assertEqual(digest in formula, not name.endswith(".zip"))
        self.assertNotEqual(self.prepare("v999.0.0").returncode, 0)

    def test_reject_incomplete_and_prerelease(self):
        self.assertNotEqual(self.prepare("v999.0.0-rc1").returncode, 0)
        (self.dist / "myne-windows-x86_64.zip").unlink()
        self.assertNotEqual(self.prepare("v999.0.0").returncode, 0)
        for file in (self.formula, self.docs):
            self.assertEqual(file.read_bytes(), (ROOT / file.relative_to(self.root)).read_bytes())
        self.assertFalse((self.dist / "SHA256SUMS").exists())
