import { cpSync, mkdirSync, readFileSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { Marked } from 'marked';

const repo = 'https://github.com/James-Oswald/Myne';
const out = 'out/site';
const guides = {
  README: 'Overview',
  'getting-started': 'Getting started',
  authoring: 'Writing a document',
  declarations: 'Declarations and tags',
  'human-review': 'Human review',
  configuration: 'Configuration and CLI',
  analysis: 'Graphs and analysis',
  publishing: 'Publishing',
  development: 'Development',
};

const page = name => (name === 'README' ? 'index' : name) + '.html';
const read = path => readFileSync(path, 'utf8');

// Keep Markdown portable between the repository and a Pages project subpath.
const markdown = new Marked({
  walkTokens(token) {
    // On phones each reference row stacks, so keep its column labels.
    if (token.type === 'table') {
      for (const row of token.rows) {
        row.forEach((cell, i) => { if (i) cell.label = token.header[i].text; });
      }
    }
    if (token.type !== 'link' && token.type !== 'image') return;
    const [path, hash] = token.href.split('#');
    if (!path || path.startsWith('https://')) return;
    const file = statSync(resolve('docs', path));
    if (path === '../site/adequacy.png') {
      token.href = '../adequacy.png';
    } else if (path.startsWith('../')) {
      token.href = repo + (file.isDirectory() ? '/tree/' : '/blob/') + 'main/' + token.href.slice(3);
    } else {
      token.href = page(path.replace(/\.md$/, '')) + (hash ? '#' + hash : '');
    }
  },
  renderer: {
    tablecell(cell) {
      if (!cell.label) return false;
      const label = cell.label.replaceAll('&', '&amp;').replaceAll('"', '&quot;');
      return `<td data-label="${label}">${this.parser.parseInline(cell.tokens)}</td>\n`;
    },
    heading({ depth, text, tokens }) {
      const id = text.toLowerCase().replace(/[^a-z0-9 -]/g, '').replaceAll(' ', '-');
      return `<h${depth} id="${id}">${this.parser.parseInline(tokens)}</h${depth}>\n`;
    },
  },
});

function writePage(path, title, body, base = '') {
  writeFileSync(out + '/' + path, `<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>${title}</title>
  <link rel="stylesheet" href="${base}style.css">
</head>
<body>
  <a class="skip" href="#content">Skip to content</a>
  <header>
    <a class="logo" href="${base}index.html">
      <svg viewBox="0 0 32 28" aria-hidden="true">
        <circle cx="16" cy="3" r="3"/>
        <circle cx="11.5" cy="10.5" r="3"/><circle cx="20.5" cy="10.5" r="3"/>
        <circle cx="7" cy="18" r="3"/><circle cx="16" cy="18" r="3"/><circle cx="25" cy="18" r="3"/>
        <circle cx="2.5" cy="25" r="2.5"/><circle cx="11.5" cy="25" r="2.5"/>
        <circle cx="20.5" cy="25" r="2.5"/><circle cx="29.5" cy="25" r="2.5"/>
      </svg>Myne
    </a>
    <nav aria-label="Main">
      <a href="${base}docs/index.html"${base ? ' aria-current="true"' : ''}>Docs</a>
      <a href="${base}example/index.html">Example</a>
      <a href="${repo}">GitHub ↗</a>
    </nav>
  </header>
  ${body}
  <footer>
    <a href="${repo}/tree/main/examples/showcase">Example project source ↗</a>
    <a href="${repo}/tree/main/docs">Markdown docs ↗</a>
  </footer>
</body>
</html>\n`);
}

rmSync(out, { recursive: true, force: true });
mkdirSync(out + '/docs', { recursive: true });
cpSync('site/style.css', out + '/style.css');
cpSync('site/adequacy.png', out + '/adequacy.png');
cpSync('out/showcase/html', out + '/example', {
  recursive: true,
  // Exclude assets copied from an earlier local build in examples/showcase/out.
  filter: source => source !== 'out/showcase/html/out',
});
// Preserve the example's relative PDF links without publishing TeX intermediates.
cpSync('out/showcase/tex/document.pdf', out + '/tex/document.pdf');
writePage('index.html', 'Myne — Mathematical documents in Lean 4', read('site/home.html'));

for (const [name, title] of Object.entries(guides)) {
  const nav = Object.entries(guides).map(([key, label]) =>
    `<a href="${page(key)}"${key === name ? ' aria-current="page"' : ''}>${label}</a>`
  ).join('\n');
  const body = markdown.parse(read('docs/' + name + '.md'));
  writePage('docs/' + page(name), title + ' · Myne', `
    <main class="manual" id="content">
      <nav aria-label="Documentation">${nav}</nav>
      <article>${body}</article>
    </main>`, '../');
}
