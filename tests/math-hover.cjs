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

// Prefix applications share all their visible text with smaller Lean terms.
// The code block carries the enclosing ranges and references to their values.
const values = new Map();
function application(children, ...apps) {
  const ranges = [2];
  for (const [start, end, leanExpr, leanType = 'Prop'] of apps) {
    const id = values.size + 1;
    values.set('lean-value-2-' + id, {dataset: {leanExpr, leanType, leanExprHints: '2 0 1 1'}});
    ranges.push(start, end, id);
  }
  return {children, dataset: {leanApps: ranges.join(' ')}};
}
function check(code, ...symbols) {
  const math = formula(code, ...symbols);
  const hits = match({
    querySelectorAll: selector => selector.startsWith('.lean-code') ? [] : [math],
    getElementById: id => values.get(id)
  });
  return math.atoms.map(el => {
    const range = hits.get(el);
    if (!range) return null;
    const {tokens, l, r} = range;
    return {...el.dataset, text: tokens.slice(l, r + 1).map(t => t.s).join('')};
  });
}
const relation = application([
  hint('R', '0 1', 'Nat → Nat → Prop', 'doc', '#R'),
  hint('a', '2 3', 'Nat'), hint('b', '4 5', 'Nat')
], [0, 5, 'R a b']);
const call = check(relation, ...'R(a,b)');
assert.equal(call[0].text, 'R(a,b)');
assert.equal(call[0].leanExpr, 'R a b');
assert.equal(call[0].leanType, 'Prop');
assert.equal(call[0].leanDef, '#R');
assert.equal(call[0].leanDoc, 'doc');
assert.equal(call[0].leanExprHints, '2 0 1 1');
assert.equal(call[2].text, 'a');
assert.equal(call[4].leanType, 'Nat');
assert.equal(check(relation, 'a', 'R', 'b')[1].leanExpr, 'R a b');
for (const wrong of ['R(b,a)', 'R(a)', 'R(a,b,a)', 'R(a,c)']) {
  assert.equal(check(relation, ...wrong)[0].text, 'R');
}
assert.equal(check(relation, 'a', '→', 'b')[1], null);
assert.equal(check(relation, 'Arrow', ...'(a,b)')[0], null);

// A custom Lean infix expands to R. Its enclosing implication should also
// match when both operands are written as calls in the displayed formula.
const custom = {children: [
  hint('a', '0 1'), hint('⋆', '0 7'), hint('b', '6 7'),
  hint('→', '0 19'),
  hint('b', '12 13'), hint('⋆', '12 19'), hint('a', '18 19')
]};
custom.children[1].dataset.leanExpr = 'R a b';
custom.children[5].dataset.leanExpr = 'R b a';
assert.equal(check(custom, ...'R(a,b)→R(b,a)')[6].text, 'R(a,b)→R(b,a)');
assert.equal(check(custom, ...'R(a,b)→R(a,b)')[6], null);

const arrow = application([
  hint('Arrow', '0 5', 'Prop → Prop → Prop'), hint('a', '6 7'), hint('b', '8 9')
], [0, 9, 'Arrow a b']);
assert.equal(check(arrow, ...'a→b')[1].leanExpr, 'Arrow a b');
assert.equal(check(arrow, ...'b→a')[1], null);
const infix = {children: [hint('a', '0 1'), hint('->', '0 6'), hint('b', '5 6')]};
infix.children[1].dataset.leanExpr = 'a → b';
assert.equal(check(infix, 'Arrow', ...'(a,b)')[0].text, 'Arrow(a,b)');
const letters = ['A', 'rro', 'w'].map(text => span(text, ['mathnormal']));
letters[1].previousElementSibling = letters[0];
letters[2].previousElementSibling = letters[1];
for (const part of check(infix, ...letters, ...'(a,b)').slice(0, 3)) {
  assert.equal(part.leanExpr, 'a → b');
  assert.equal(part.text, 'Arrow(a,b)');
}

// The implication case of the logic example's truth lemma.
const agrees = application([
  hint('Agrees', '0 6', 'Context → Valuation → Formula → Prop'),
  hint('Δ', '7 9', 'Context'), hint('v', '10 11', 'Valuation'),
  hint('(', '12 21', 'Formula'), hint('A', '13 14', 'Formula'),
  hint('⟶', '13 20', 'Formula'), hint('B', '19 20', 'Formula'), hint(')', '12 21', 'Formula')
], [0, 21, 'Propositional.Utils.Agrees Δ v (A ⟶ B)']);
const agreement = check(agrees, ...'D(Δ,v,A→B)');
assert.equal(agreement[0].text, 'D(Δ,v,A→B)');
assert.equal(agreement[7].text, 'A→B');
assert.equal(check(agrees, 'Agrees', ...'(Δ,v,', 'Arrow', ...'(A,B))')[0].leanType, 'Prop');
assert.equal(check(agrees, ...'D(Δ,v,B→A)')[0], null);
const derives = application([
  hint('Derives', '0 7'), hint('Γ', '8 10'), hint('A', '11 12')
], [0, 12, 'Propositional.Derives Γ A']);
assert.equal(check(derives, ...'Γ⊢A')[1].leanExpr, 'Propositional.Derives Γ A');
const premises = {children: [
  hint('v', '0 1'), hint('⊨', '0 7'), hint('Γ', '5 7'),
  hint('v', '9 10'), hint('⊨', '9 15'), hint('A', '14 15'),
  hint('Γ', '17 19'), hint('▻', '17 24'), hint('A', '23 24')
]};
const model = check(premises, ...'v⊨Γ,v⊨A');
assert.equal(model[1].text, 'v⊨Γ');
assert.equal(model[3], null);
assert.equal(model[5].text, 'v⊨A');
assert.equal(check(premises, ...'Γ,A')[1].text, 'Γ,A');

// Definition 1.3. Lean puts the braces and the binding comma in spans
// covering the entire quantifier. The same block binds A and Γ earlier.
const implicitA = hint('A', '1658 1659', 'Formula');
implicitA.id = 'subset-A';
const forall = hint('∀ {', '1653 1683');
forall.dataset.leanExpr = '∀ {A : Formula}, A ∈ Γ → A ∈ Δ';
const subsetBody = [
  hint('A', '1662 1663', 'Formula', null, '#subset-A'),
  hint('∈', '1662 1670'), hint('Γ', '1668 1670', 'Context', null, '#subset-Gamma'),
  hint('→', '1662 1683'),
  hint('A', '1675 1676', 'Formula', null, '#subset-A'),
  hint('∈', '1675 1683'), hint('Δ', '1681 1683', 'Context')
];
const subset = {children: [
  hint('A', '1504 1505', 'Formula', null, '#mem-A'),
  hint('Γ', '1501 1503', 'Context', null, '#mem-Gamma'),
  forall, implicitA, hint('}, ', '1653 1683'), ...subsetBody
]};
const bounded = check(subset, ...'∀A∈Γ,A∈Δ');
assert.equal(bounded[0].text, '∀A∈Γ,A∈Δ');
assert.equal(bounded[0].leanExpr, forall.dataset.leanExpr);
assert.equal(bounded[0].leanType, 'Prop');
assert.equal(bounded[1].leanDef, '#subset-A');
assert.equal(bounded[2].text, 'A∈Γ');
assert.equal(bounded[3].leanDef, '#subset-Gamma');
assert.equal(bounded[5].leanDef, '#subset-A');
assert.equal(bounded[6].text, 'A∈Δ');
assert.equal(check(subset, ...'∀A,A∈Γ→A∈Δ')[0].text, '∀A,A∈Γ→A∈Δ');
for (const mismatch of ['∀A∈Δ,A∈Γ', '∀A∈Γ,A∈Γ', '∃A∈Γ,A∈Δ', '∀A∈Γ,', '∀A∈ΓA∈Δ']) {
  assert.equal(check(subset, ...mismatch)[0], null);
}
for (const [open, close] of [['∀ (', '),'], ['∀ ⦃', '⦄,'], ['forall', ',']]) {
  const typed = {children: [
    hint(open, '1600 1683'), implicitA, hint(':', '1600 1683'),
    hint('Formula', '1660 1661', 'Type'), hint(close, '1600 1683'), ...subsetBody
  ]};
  assert.equal(check(typed, ...'∀A∈Γ,A∈Δ')[0].text, '∀A∈Γ,A∈Δ');
}
const exists = {children: [
  hint('∃', '1653 1683'), implicitA, hint(',', '1653 1683'),
  ...subsetBody.slice(0, 3), hint('∧', '1662 1683'), ...subsetBody.slice(4)
]};
assert.equal(check(exists, ...'∃A∈Γ,A∈Δ')[0].text, '∃A∈Γ,A∈Δ');
assert.equal(check(exists, ...'∀A∈Γ,A∈Δ')[0], null);
const direct = {children: [
  hint('∀', '1653 1683'), implicitA, hint('∈', '1653 1683'),
  hint('Γ', '1668 1670', 'Context'), hint(',', '1653 1683'), ...subsetBody.slice(4)
]};
assert.equal(check(direct, ...'∀A∈Γ,A∈Δ')[0].text, '∀A∈Γ,A∈Δ');
