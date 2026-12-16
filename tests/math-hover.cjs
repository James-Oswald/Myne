// Exercise the matcher with Lean byte ranges and visible KaTeX atoms. No
// browser or extra packages are needed to run these cases in the test suite.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const source = fs.readFileSync(require.resolve('../assets/math-hover.js'), 'utf8');
const match = vm.runInNewContext(source + '\nmyneMathHovers');

function span(textContent, classes = []) {
  return {
    textContent, dataset: {}, closest: () => null,
    classList: {contains: name => classes.includes(name), add: name => classes.push(name)}
  };
}
function hint(text, range, type = 'Prop', doc, def) {
  const el = span(text);
  el.dataset = {leanRange: range, leanType: type, leanDoc: doc, leanDef: def};
  return el;
}
function formula(code, ...symbols) {
  const atoms = symbols.map(s => typeof s === 'string' ? span(s) : s);
  return {atoms, querySelectorAll: () => atoms, closest: () => code && {querySelector: () => code}};
}
const binder = hint('A', '0 1');
binder.id = 'lean-def-0-1';
const A = hint('A', '5 6', 'Prop', undefined, 'index.html#lean-def-0-1');
const identity = {children: [
  binder, A, hint('-> ', '5 11'), hint('A', '10 11', 'Prop', undefined, A.dataset.leanDef),
  span('by', ['kw']), hint('A', '23 24', 'Nat')
]};
const nested = {children: [
  hint('A', '0 1', 'Formula'), hint('⋏', '0 13', 'Formula', 'conjunction'),
  hint('(', '6 13', 'Formula'), hint('B', '7 8', 'Formula'),
  hint('⋎', '7 12', 'Formula'), hint('A', '11 12', 'Formula'), hint(')', '6 13', 'Formula'),
  hint('⟶', '0 19', 'Formula', 'implication', 'other.html#impl'), hint('B', '18 19', 'Formula')
]};
const chain = {children: [
  hint('A', '0 1'), hint('→', '0 13'), hint('B', '6 7'), hint('→', '6 13'), hint('A', '12 13')
]};
const name = hint('Z', '2 3', 'True', 'doc');
name.id = 'theorem-Z';
name.previousElementSibling = span('theorem');
const simple = formula(identity, 'A', '→', 'A');
const compound = formula(nested, 'A', '∧', '(', 'B', '∨', 'A', ')', '→', 'B');
const right = formula(chain, 'A', '→', 'B', '→', 'A');
const wrong = formula(chain, '(', 'A', '→', 'B', ')', '→', 'A');
const partial = formula(identity, 'A', '→', 'C');
const ambiguous = formula({children: [A, hint('A', '42 43', 'Nat')]}, 'A');
const prose = formula(null, 'A', 'Z');
const ranges = match({querySelectorAll: selector => selector.startsWith('.lean-code')
  ? [name] : [simple, compound, right, wrong, partial, ambiguous, prose]});
function capture(formula, position) {
  const range = ranges.get(formula.atoms[position]);
  if (!range) return null;
  return range.tokens.slice(range.l, range.r + 1).map(t => t.el.textContent).join('');
}
assert.equal(capture(simple, 0), 'A');
assert.equal(capture(simple, 1), 'A→A');
assert.equal(capture(simple, 2), 'A');
assert.equal(simple.atoms[0].dataset.leanType, 'Prop');
assert.equal(simple.atoms[2].dataset.leanDef, '#lean-def-0-1');
assert.equal(compound.atoms[0].dataset.leanType, 'Formula');
assert.equal(compound.atoms[1].dataset.leanDoc, 'conjunction');
assert.equal(compound.atoms[7].dataset.leanDef, 'other.html#impl');
assert.equal(capture(compound, 4), 'B∨A');
assert.equal(capture(compound, 1), 'A∧(B∨A)');
assert.equal(capture(compound, 7), 'A∧(B∨A)→B');
assert.equal(capture(right, 1), 'A→B→A');
assert.equal(capture(right, 3), 'B→A');
assert.equal(capture(wrong, 5), null);
assert.equal(capture(wrong, 2), null);
assert.equal(capture(partial, 0), 'A');
assert.equal(capture(partial, 1), null);
assert.equal(capture(partial, 2), null);
assert.equal(capture(ambiguous, 0), null);
assert.equal(capture(prose, 0), null);
assert.equal(prose.atoms[1].dataset.leanDef, '#theorem-Z');
