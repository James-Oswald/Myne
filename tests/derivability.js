// Run inside the generated logic page. Dispatching events directly on the
// hints would miss invisible KaTeX layout cells that intercept the pointer.
window.addEventListener('load', () => {
  const rules = document.querySelectorAll('.lean-block.def .katex-display .mfrac');
  const tooltip = document.getElementById('myne-lean-tooltip');
  const failures = [];
  const implications = [];
  for (const [i, rule] of rules.entries()) {
    const expressions = [];
    for (const el of rule.querySelectorAll('span')) {
      if (el.childElementCount || !el.textContent.trim() || el.classList.contains('vlist-s')) continue;
      el.scrollIntoView({block: 'center', inline: 'center'});
      const rect = el.getBoundingClientRect();
      const x = rect.left + rect.width / 2, y = rect.top + rect.height / 2;
      const target = document.elementFromPoint(x, y);
      target?.dispatchEvent(new PointerEvent('pointerover', {bubbles: true, clientX: x, clientY: y}));
      const expr = tooltip.querySelector('.lean-expression')?.textContent;
      const line = document.querySelector('.lean-math-line')?.getBoundingClientRect();
      if (target !== el || tooltip.hidden || !expr || !line || x < line.left || x > line.right) {
        failures.push(`rule ${i + 1}, ${el.textContent} hit ${target?.className}`);
      }
      expressions.push(expr);
      document.dispatchEvent(new KeyboardEvent('keydown', {key: 'Escape'}));
    }
    if (expressions.includes('Propositional.Formula.impl A B')) implications.push(expressions);
  }
  const elimination = ['Derives Γ (A ⟶ B)', 'Derives Γ A', 'Derives Γ B'];
  if (rules.length !== 11 || !implications.some(row =>
    elimination.every(expr => row.includes('Propositional.' + expr)))) {
    failures.push('missing rule or incomplete implication elimination');
  }
  document.body.textContent = 'derivability: ' + (failures.join(', ') || 'ok');
});
