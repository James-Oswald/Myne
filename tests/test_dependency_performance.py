"""Graph pruning regressions: survivor order, edges, and cycle semantics."""
import re
import shutil
import tempfile
import unittest
from pathlib import Path

from test_myne import run


def graph(html):
    names = re.findall(r'class=dependency-name x="0" y="-2">([^<]+)</text>', html)
    edges = {(names[int(a)], names[int(b)])
             for a, b in re.findall(r'class=dependency-edge data-from="(\d+)" data-to="(\d+)"', html)}
    return names, edges


class DependencyPruningTests(unittest.TestCase):
    def render(self, source, *args):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "main.lean").write_text(source, encoding="utf-8")
            result = run("-i", "main.lean", *args, cwd=root)
            self.assertEqual(result.returncode, 0, result.stderr)
            path = root / "out/html/dependencies.html"
            return graph(path.read_text(encoding="utf-8")) if path.exists() else ([], set())

    def test_cascading_prune_and_stable_survivor_edges(self):
        source = """/-! # Dependencies -/
/--
@capture block
-/
def dead_leaf : Nat := 0
def live_leaf : Nat := 0
def dead_middle : Nat := dead_leaf
def live_middle : Nat := live_leaf
def dead_tip : Nat := dead_middle
theorem retain : live_middle = live_middle := rfl
-- Basic mode conservatively detects text references even in comments.
def cycle_a : Nat := 0 -- cycle_b
def cycle_b : Nat := cycle_a
def independent : Nat := 0
theorem tail : True := trivial
--myne:end
"""
        names, edges = self.render(source)
        self.assertEqual(names, ["live_leaf", "live_middle", "retain", "cycle_a", "cycle_b", "tail"])
        self.assertEqual(edges, {("live_leaf", "live_middle"), ("live_middle", "retain"),
                                 ("cycle_a", "cycle_b"), ("cycle_b", "cycle_a")})

    def test_all_unused_definitions_disappear(self):
        names, edges = self.render("""/-! # Dependencies -/
/--
@capture block
-/
def first : Nat := 0
def second : Nat := first
--myne:end
""")
        self.assertEqual((names, edges), ([], set()))

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_elaborated_edges_survive_compaction(self):
        source = """/-! # Dependencies -/
/--
@capture block
-/
def dead : Nat := 0
def live : Nat := 0
def dead_tip : Nat := dead
theorem anchor : live = 0 := rfl
--myne:end
"""
        self.assertEqual(self.render(source, "--elaborated-deps"),
                         (["live", "anchor"], {("live", "anchor")}))
