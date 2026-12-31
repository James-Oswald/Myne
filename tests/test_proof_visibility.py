"""Lean statement views in generated HTML."""
from html.parser import HTMLParser
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from test_myne import run


class CodeViews(HTMLParser):
    """Read both views, including spans nested inside highlighted proofs."""
    def __init__(self, html):
        super().__init__()
        self.full = ""
        self.folded = ""
        self.in_code = False
        self.proof_depth = 0
        self.feed(html)

    def handle_starttag(self, tag, attrs):
        if tag == "pre":
            self.in_code = dict(attrs).get("class") == "lean-code"
        if self.in_code and tag == "span":
            data = dict(attrs)
            if self.proof_depth or data.get("class") == "lean-proof":
                self.proof_depth += 1
            elif data.get("class") == "lean-proof-summary":
                self.folded += data["data-text"]

    def handle_endtag(self, tag):
        if tag == "pre":
            self.in_code = False
        if tag == "span" and self.proof_depth:
            self.proof_depth -= 1

    def handle_data(self, data):
        if self.in_code:
            self.full += data
            if not self.proof_depth:
                self.folded += data


class ProofVisibilityTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.config = self.root / "myne.toml"
        self.config.write_text('root = "Main.lean"\nformat = "both"\n')
        self.source = self.root / "Main.lean"
        self.source.write_text(
            "/-- @nl Every number equals itself.\n@proof By reflexivity. -/\n"
            "theorem reflExample (n : Nat) : n = n := by\n  rfl\n"
        )
        self.web = self.root / "out/html"

    def build(self, *flags):
        result = run(*flags, cwd=self.root)
        self.assertEqual(result.returncode, 0, result.stderr)
        return (self.web / "index.html").read_text()

    def test_default_cli_manifest_and_print(self):
        expanded = self.build()
        self.assertIn("Hide proofs</button>", expanded)
        self.assertNotIn("data-hide-proofs=", expanded)
        original_tex = (self.root / "out/tex/Main.tex").read_bytes()
        folded = self.build("--hide-proofs", "-a0")
        self.assertIn('data-hide-proofs="true"', folded)
        self.assertIn('aria-pressed="true">Show proofs</button>', folded)
        self.assertIn('Hide Lean code</button>', folded)
        self.assertIn("<em>Proof.</em> By reflexivity.", folded)
        self.assertEqual(CodeViews(folded).folded, "theorem reflExample (n : Nat) : n = n := by ...")
        self.assertEqual(CodeViews(folded).full, CodeViews(expanded).full)
        self.assertFalse((self.root / "out/.myne-analysis").exists())
        self.assertEqual((self.root / "out/tex/Main.tex").read_bytes(), original_tex)
        self.assertEqual(self.build("-b"), folded)
        self.config.write_text(self.config.read_text() + "[web]\nhideProofs = true\n")
        self.assertEqual(self.build(), folded)
        self.config.write_text(self.config.read_text().replace("true", "false"))
        self.assertEqual(self.build(), expanded)
        self.assertEqual(self.build("--hide-proofs"), folded)
        self.config.write_text(self.config.read_text().replace("false", "sometimes"))
        self.assertIn("hideProofs must be true or false", run(cwd=self.root).stderr)

    def test_captures_keep_statements_and_nonproof_code(self):
        code = """namespace Sample
def x : Nat := by exact 3
scoped instance : Inhabited Nat where
  default := 0
def text := "theorem fake := by"
@[simp] private theorem first (n : Nat := 1) :
    (let k := n; k) = n /- := by -/ :=
  by
    have proof : n = n := by rfl
    exact proof -- end of first
/-- Second statement. -/
lemma second : True := trivial
lemma matched (b : Bool) : match b with
  | true => True
  | false => True := by cases b <;> trivial
theorem third : ∀ n : Nat, n = n
  | 0 => rfl
  | n+1 => rfl
end Sample"""
        self.source.write_bytes(("/-! @capture block -/\n" + code + "\n--myne:end\n")
                                .replace("\n", "\r\n").encode())
        views = CodeViews(self.build("-b"))
        self.assertEqual(views.full, code)
        self.assertEqual(views.folded, code.split(" -/ :=")[0] + """ -/ := by ...
/-- Second statement. -/
lemma second : True := by ...
lemma matched (b : Bool) : match b with
  | true => True
  | false => True := by ...
theorem third : ∀ n : Nat, n = n
  := by ...
end Sample""")

    def test_definitions_only(self):
        self.source.write_text("/-- A value. -/\ndef answer : Nat := by exact 42\n")
        html = self.build("--hide-proofs")
        self.assertNotIn("proof-visibility-toggle", html)
        self.assertEqual(CodeViews(html).folded, "def answer : Nat := by exact 42")

    @unittest.skipUnless(shutil.which("node"), "Node.js is not installed")
    def test_reader_can_switch_between_all_three_views(self):
        self.build("-b")
        script = """
const assert = require('node:assert/strict');
const source = require('node:fs').readFileSync(process.argv[1], 'utf8');
const sessionStorage = new Map(), localStorage = new Map();
for(const storage of [sessionStorage,localStorage]){
  storage.setItem = storage.set;
  storage.getItem = storage.get;
}
function page(initial){
  const button = () => ({
    setAttribute(name,value){ this[name] = value; },
    addEventListener(name,action){ this[name] = action; }
  });
  const proof = button(), code = button(), block = {};
  const summary = {dataset:{text:':= by ...'}};
  const root = {dataset:initial?{hideProofs:'true'}:{}};
  const document = {
    body:{dataset:{}},documentElement:root,baseURI:'https://example.org/book/section.html',
    querySelector:s=>({'.proof-visibility-toggle':proof,'.code-visibility-toggle':code}[s]),
    querySelectorAll:s=>({'.lean-proof-summary':[summary],'.lean-code':[block]}[s]||[]),
    addEventListener(name,fn){if(name==='DOMContentLoaded')fn()}
  };
  require('node:vm').runInNewContext(source,{document,window:{},localStorage,sessionStorage,URL});
  return {proof,code,summary,root,block};
}
const {proof,code,summary,root,block} = page(true);
assert.equal(summary.textContent, ':= by ...');
assert.equal(proof.textContent,'Show proofs');
assert.equal(block.hidden,false);
code.click();
assert.equal(block.hidden,true);
assert.equal(proof.disabled,true);
code.click();
assert.equal(proof.disabled,false);
assert.equal(root.dataset.hideProofs,'true');
proof.click();
assert.equal(proof.textContent,'Hide proofs');
assert.equal(summary.textContent,'');
assert.equal(page(true).root.dataset.hideProofs,'false');
proof.click();
assert.equal(page(true).root.dataset.hideProofs,'true');
assert.equal(page(false).root.dataset.hideProofs,'false');
"""
        subprocess.run(["node", "-e", script, str(self.web / "runtime.js")], check=True)

    @unittest.skipUnless(shutil.which("lean"), "Lean is not installed")
    def test_hover_states_and_dependencies_survive_folding(self):
        self.source.write_text(self.source.read_text() +
                               "/-- A consequence. -/\ntheorem next : 1 = 1 := reflExample 1\n")
        expanded = self.build("-a1")
        graph = (self.web / "dependencies.html").read_text()
        folded = self.build("-a1", "-b")
        self.assertEqual(graph, (self.web / "dependencies.html").read_text())
        self.assertIn('data-from="0" data-to="1"', graph)
        code = folded.split('<pre class="lean-code">', 1)[1].split("</pre>")[0]
        self.assertIn(code, expanded)
        statement, proof = code.split("<span class=lean-proof>")
        self.assertIn("data-lean-type", statement)
        self.assertNotIn("lean-step", statement)
        self.assertIn("lean-step", proof)
        self.assertIn("data-lean-goals", proof)
        self.assertNotIn("reflExample 1", CodeViews(folded).folded)
