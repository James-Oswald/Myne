"""Tests for the experimental pipeline; no external Lean or DistriLake required."""
from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SCRIPT = Path(__file__).resolve().parents[1] / "tools/lean_build.py"


@unittest.skipUnless(sys.platform == "linux", "experimental adapter is Linux only")
class LeanBuildTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.project = self.root / "project with spaces"
        self.project.mkdir()
        (self.project / "lakefile.toml").write_text('name = "Fixture"\n')
        self.bin = self.root / "bin"
        self.bin.mkdir()
        self.env = {**os.environ, "PATH": str(self.bin) + os.pathsep + os.environ["PATH"],
                    "TEST_ROOT": str(self.root)}
        self.trace = self.root / "calls.log"
        tool = '''#!/usr/bin/env python3
import json, os, pathlib, sys, tomllib
root = pathlib.Path(os.environ["TEST_ROOT"])
name = pathlib.Path(sys.argv[0]).name
args = sys.argv[1:]
with (root / "calls.log").open("a") as log:
    log.write(json.dumps([name, *args]) + "\\n")
if name == "lake" and args[:2] == ["env", "lean"]:
    print(root)
elif name == "distrilake" and args[0] == "profile":
    pathlib.Path(args[args.index("--out")+1]).write_text('{}')
elif name == "distrilake" and args[0] == "build":
    if os.getenv("FAIL_BUILD"):
        sys.exit(8)
    config = tomllib.loads(pathlib.Path(args[1]).read_text())
    pathlib.Path(config["lean_dag"]).write_text('{"completed": true}')
elif name == "lake" and args == ["--no-build", "build"] and os.getenv("FAIL_CURRENT"):
    sys.exit(3)
'''
        for name in ("lake", "lean", "distrilake", "myne"):
            path = self.bin / name
            path.write_text(tool)
            path.chmod(0o755)

    def run_adapter(self, *args, extra_env=None):
        result = subprocess.run([sys.executable, str(SCRIPT), "--project", str(self.project),
                                 "--output", str(self.root / "out"), "--myne", str(self.bin / "myne"),
                                 "--timeout", "5", *args], env={**self.env, **(extra_env or {})},
                                text=True, capture_output=True)
        calls = [json.loads(line) for line in self.trace.read_text().splitlines()] if self.trace.exists() else []
        return result, calls

    def test_lake_then_full_analysis(self):
        result, calls = self.run_adapter("--no-cache")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(calls[:2], [["lake", "build"], ["lake", "--no-build", "build"]])
        self.assertIn("-A", calls[-1]); self.assertIn("--no-cache", calls[-1])
        self.assertFalse(any(c[0] == "distrilake" for c in calls))

    def test_loopback_peers_and_stage_order(self):
        if len(os.sched_getaffinity(0)) < 2:
            self.skipTest("needs two available CPU slots")
        result, calls = self.run_adapter("--backend", "distrilake", "--local-peers", "2", "--slots", "2")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual([c[1] for c in calls if c[0] == "distrilake"],
                         ["profile", "check", "check", "build", "build"])
        self.assertEqual(calls[-2], ["lake", "--no-build", "build"])
        self.assertIn("-A", calls[-1])
        configs = [c[2] for c in calls if c[:2] == ["distrilake", "check"]]
        import tomllib
        rows = [tomllib.loads(Path(p).read_text()) for p in configs]
        self.assertEqual({r["id"] for r in rows}, {1, 2})
        self.assertEqual({r["n"] for r in rows}, {1})
        for row in rows:
            self.assertTrue(all(s.startswith("127.0.0.1:") for s in row["worker_addr"]))
            self.assertEqual(row["supernode"], [[1, 2]])

    def test_distrilake_failure_is_not_hidden(self):
        result, calls = self.run_adapter("--backend", "distrilake", "--slots", "1", extra_env={"FAIL_BUILD": "1"})
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(any(c[0] == "myne" or c == ["lake", "build"] for c in calls))

    def test_outdated_artifacts_are_not_rebuilt(self):
        result, calls = self.run_adapter("--backend", "distrilake", "--slots", "1", extra_env={"FAIL_CURRENT": "1"})
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(calls[-1], ["lake", "--no-build", "build"])
        self.assertFalse(any(c[0] == "myne" or c == ["lake", "build"] for c in calls))
        self.assertEqual(json.loads((self.project / ".lake/myne-distrilake/local.dlake").read_text()), {})

    def test_wrong_config_project_rejected_before_network(self):
        cfg = self.root / "wrong.toml"
        cfg.write_text(f'lean_project = {json.dumps(str(self.root))}\nlean = {json.dumps(str(self.bin / "lean"))}\n')
        result, calls = self.run_adapter("--backend", "distrilake", "--peer-config", str(cfg))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("absolute Myne project path", result.stderr)
        self.assertFalse(any(c[0] == "distrilake" for c in calls))


if __name__ == "__main__":
    unittest.main()
