"""Graph pruning regressions: survivor order, edges, and cycle semantics."""
import json
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from test_myne import run


def graph(html):
    names = re.findall(r'class=dependency-name x="0" y="-2">([^<]+)</text>', html)
    edges = {(names[int(a)], names[int(b)])
             for a, b in re.findall(r'class=dependency-edge data-from="(\d+)" data-to="(\d+)"', html)}
    pairs = re.search(r'<script id="dependency-pairs" type="application/json">(.*?)</script>', html)
    if pairs:
        ids = json.loads(pairs[1])
        edges = {(names[a], names[b]) for a, b in zip(ids[::2], ids[1::2])}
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

    @unittest.skipUnless(shutil.which("node"), "Node.js is not installed")
    def test_spatial_projection_keeps_arrows_attached_through_orbit(self):
        subprocess.run(["node", str(Path(__file__).with_name("graph-space.cjs"))], check=True)

    def test_node_labels_prefer_titles_only_for_their_own_declaration(self):
        names, edges = self.render("""/-! # Labels -/
/-- @name A starting value -/
def seed := 1
/-- No title. -/
theorem plain : seed = 1 := rfl
/-!
@name
One result
@capture block
-/
theorem single : seed = 1 := plain
--myne:end
/-! @name Two results -/
theorem left : seed = 1 := single
theorem right : seed = 1 := left
--myne:end
/-! @capture block
@name Shared even after pruning -/
def unused := 2
theorem survivor : True := trivial
--myne:end
""")
        self.assertEqual(names, ["A starting value", "plain", "One result", "left", "right", "survivor"])
        self.assertIn(("A starting value", "plain"), edges)
        self.assertIn(("One result", "left"), edges)
        self.assertIn(("left", "right"), edges)

    def test_node_labels_are_set_at_build_time(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "main.lean").write_text("""/-! # Labels -/
/-- @name A & B -/
theorem first : True := trivial
/-- @name A & B -/
theorem second : True := first
""", encoding="utf-8")
            config = root / "myne.toml"
            for mode, expected in (("name", ["A &amp; B"] * 2), ("lean", ["first", "second"])):
                config.write_text(f'root = "main.lean"\n[web]\ndependencyGraphLabels = "{mode}"\n')
                result = run(cwd=root)
                self.assertEqual(result.returncode, 0, result.stderr)
                html = (root / "out/html/dependencies.html").read_text(encoding="utf-8")
                self.assertEqual(graph(html)[0], expected)
                self.assertNotIn('data-graph-action=labels', html)
                self.assertIn('data-graph-action=layout', html)
                self.assertIn(f'aria-label="Open {expected[0]}"', html)
                self.assertIn('data-lean-name="first"', html)
                self.assertIn('data-doc-name="A &amp; B"', html)
                self.assertIn('data-from="0" data-to="1"', html)
                self.assertIn('href="index.html#decl-2"', html)
            config.write_text('root = "main.lean"\n[web]\ndependencyGraphLabels = "other"\n')
            result = run(cwd=root)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("dependencyGraphLabels must be name or lean", result.stderr)

    def test_cascading_prune_and_stable_survivor_edges(self):
        source = """/-! # Dependencies -/
/-!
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

    def test_dense_graph_preserves_every_directed_edge_and_label(self):
        names = [f"decl_{i}" for i in range(30)]
        source = "/-! # Dense graph -/\n/-!\n@capture block\n-/\n"
        for i, name in enumerate(names):
            source += f"theorem {name} : True := trivial -- " + " ".join(names[:i]) + "\n"
        self.assertEqual(self.render(source + "--myne:end\n"),
                         (names, {(a, b) for i, b in enumerate(names) for a in names[:i]}))

    def test_all_unused_definitions_disappear(self):
        names, edges = self.render("""/-! # Dependencies -/
/-!
@capture block
-/
def first : Nat := 0
def second : Nat := first
--myne:end
""")
        self.assertEqual((names, edges), ([], set()))

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_unresolved_names_fall_back_without_losing_elaborated_edges(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "main.lean").write_text("""/-! # Dependencies -/
structure Machine where
  eval_partrec : True
/-- A prerequisite. -/
theorem foundation : True := trivial
namespace TM
/-- Shares its short name with a structure field. -/
theorem eval_partrec : True := foundation
end TM
/-- Uses the ambiguous declaration. -/
theorem client : True := TM.eval_partrec
notation "theSeed" => foundation
/-- Uses a prerequisite through notation. -/
theorem byNotation : True := theSeed -- client
/-- Lean prints this constant's name without the quotes. -/
theorem «quoted» : True := foundation
namespace Left
/-- One of two documented declarations with the same short name. -/
theorem twin : True := foundation
end Left
namespace Right
/-- The other declaration. -/
theorem twin : True := trivial
end Right
/-- A text match on twin alone would select both. -/
theorem usesTwin : True := Right.twin
""", encoding="utf-8")
            result = run("-i", "main.lean", "--lean-analysis", cwd=root)
            self.assertEqual(result.returncode, 0, result.stderr)
            for name, reason in (("eval_partrec", "ambiguous name"),
                                 ("«quoted»", "no matching declaration")):
                self.assertIn(f"warning: cannot resolve elaborated declaration {name} "
                              f"in main.lean ({reason}); using text matching", result.stderr)
            html = (root / "out/html/dependencies.html").read_text(encoding="utf-8")
            self.assertIn("Edges involving unresolved declarations use text matching", html)
            _, edges = graph(html)
            self.assertIn(("foundation", "eval_partrec"), edges)
            self.assertIn(("eval_partrec", "client"), edges)
            self.assertIn(("foundation", "«quoted»"), edges)
            self.assertIn(("foundation", "byNotation"), edges)
            self.assertNotIn(("client", "byNotation"), edges)
            self.assertNotIn(("twin", "usesTwin"), edges)
            self.assertNotIn(("twin", "twin"), edges)

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_elaborated_edges_survive_compaction(self):
        source = """/-! # Dependencies -/
/-!
@capture block
@name Several declarations
-/
def dead : Nat := 0
def live : Nat := 0
def dead_tip : Nat := dead
theorem anchor : live = 0 := rfl
--myne:end
/-- @name Other result -/
theorem other : live = 0 := anchor
"""
        self.assertEqual(self.render(source, "--elaborated-deps"),
                         (["live", "anchor", "Other result"],
                          {("live", "anchor"), ("live", "Other result"), ("anchor", "Other result")}))
