import { cpSync, mkdirSync, readFileSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { Marked } from 'marked';

const repo = 'https://github.com/James-Oswald/Myne';
const out = 'out/site';
const guides = {
  README: 'Overview',
  downloads: 'Downloads',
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
    } else if (path === '../examples/conjunction/Conjunction.lean') {
      token.href = '../Conjunction.lean';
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

// Both views use the same highlighted declaration and Lean data. Keep local
// definition jumps inside the pane where the reader clicked.
function homepage() {
  const source = read('examples/conjunction/Conjunction.lean');
  const html = read('out/conjunction/html/index.html').replaceAll('data-lean-def="index.html#', 'data-lean-def="#');
  const output = html.match(/<div class="lean-block theorem">[\s\S]*?(?=<\/main>)/)?.[0];
  const code = output?.match(/<pre class="lean-code"><code>([\s\S]*?)<\/code><\/pre>/)?.[1];
  const comment = source.match(/^\/--[\s\S]*?-\/\s*/)?.[0];
  if (!code || !comment || comment + code.replace(/<[^>]+>/g, '') !== source.trimEnd()) {
    throw new Error('Homepage example must reproduce Conjunction.lean');
  }
  const doc = comment.replaceAll('&', '&amp;').replaceAll('<', '&lt;')
    .replace(/^@\w+/gm, '<b>$&</b>');
  // Goal and tooltip terms resolve their definition links from value
  // templates. Give the source its own file number, sharing the doc text.
  const values = output.match(/<template id="lean-value-.*?<\/template>/gs) ?? [];
  const highlighted = (code + values.join(''))
    .replaceAll('id="decl-', 'id="source-decl-')
    .replaceAll('lean-def-0-', 'lean-def-1-')
    .replaceAll('lean-value-0-', 'lean-value-1-')
    .replaceAll('-hints="0 ', '-hints="1 ');
  const hint = code.includes('data-lean-goal-hints')
    ? 'Hover over <code>h</code> on either side, then over <code>∧</code> in its type. Open the arrow after <code>intro h</code> to see the goal.'
    : 'The doc comment becomes the statement and proof above the Lean code.';
  return read('site/home.html')
    .replace('<!-- source -->', () => `<span class="doc-comment">${doc}</span>${highlighted}`)
    .replace('<!-- output -->', () => output)
    .replace('<!-- hint -->', hint);
}

function writePage(path, title, body, base = '') {
  const home = path === 'index.html';
  const downloads = path === 'docs/downloads.html';
  writeFileSync(out + '/' + path, `<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>${title}</title>
  <link rel="icon" type="image/svg+xml" href="${base}myne.svg">${home ? `
  <link rel="stylesheet" href="example/style.css">
  <link rel="stylesheet" href="example/katex/katex.min.css">
  <script defer src="example/katex/katex.min.js"></script>
  <script defer src="example/katex/contrib/auto-render.min.js"></script>
  <script defer src="example/runtime.js"></script>` : ''}
  <link rel="stylesheet" href="${base}style.css">
</head>
<body>
  <a class="skip" href="#content">Skip to content</a>
  <header class="masthead">
    <a class="logo" href="${base}index.html">
      <img src="${base}myne.svg" width="42" height="42" alt="">Myne
    </a>
    <nav aria-label="Main">
      <a href="${base}docs/index.html"${!home && !downloads ? ' aria-current="true"' : ''}>Docs</a>
      <a href="${base}docs/downloads.html"${downloads ? ' aria-current="page"' : ''}>Downloads</a>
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
cpSync('site/myne.svg', out + '/myne.svg');
cpSync('site/adequacy.png', out + '/adequacy.png');
cpSync('out/showcase/html', out + '/example', {
  recursive: true,
  // Exclude assets copied from an earlier local build in examples/showcase/out.
  filter: source => source !== 'out/showcase/html/out',
});
// Preserve the example's relative PDF links without publishing TeX intermediates.
cpSync('out/showcase/tex/document.pdf', out + '/tex/document.pdf');
cpSync('examples/conjunction/Conjunction.lean', out + '/Conjunction.lean');
writePage('index.html', 'Myne — Mathematical documents in Lean 4', homepage());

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
