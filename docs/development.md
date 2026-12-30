# Developing Myne

## Build and test

From the repository root, run

```sh
git submodule update --init --recursive
make CC=cc
python3 -m unittest discover -s tests -v
```

Make prefers TCC when available and falls back to `cc`. Override it with
`CC=cc` or `CC=tcc`. The build links the C modules in `src/` into one
executable in `bin/`. Edit browser sources in `assets/` and the Lean helper
in `tools/lean_hover.lean`. Make regenerates the ignored `.inc` files.

The end-to-end tests exercise the CLI, mixed Lean and TeX inputs, HTML,
references, live previews and caching. Install Node.js, Lean 4 and
`latexmk` with TeX Live. With `google-chrome` or `chromium` on the path,
the tests also check pointer targets in the rendered natural deduction
rules. Check the test summary for skips.
[CI](../.github/workflows/build-action-pdf.yml) also tests the build action's
PDF links. Run `make pdfs` to build the example documents locally.

## Choose a level for new Lean features

Keep [analysis levels](analysis.md#choose-the-analysis-mode) predictable as
features are added. Level 0 should give immediate feedback while writing,
with no Lean or Lake startup. Keep level 1 useful for frequent rebuilds by
sharing one elaboration per file and limiting hovers to one level. Reserve
recursive work for level 2 and coverage of appendix proofs for level 3.
Both the cost of a cold build and the work repeated after an edit matter.
Use these goals to decide where a feature belongs. Build times depend on
the document, toolchain and cache.

## Preview the documentation site

Install Node.js 20 or newer, TeX Live and `latexmk`. From the repository root, run

```sh
npm ci --prefix site
make site
python3 -m http.server 8080 --bind 127.0.0.1 --directory out/site
```

Open `http://127.0.0.1:8080/`. Run `make site` again after edits.
The site uses the Markdown files in `docs/` and builds the
[showcase](../examples/showcase) as HTML and PDF. The homepage and each
example page link to `out/site/tex/document.pdf`. To match the published example, install
Lean 4.36.0 and run `make site SHOWCASE_FLAGS=--lean-analysis`. This enables
proof-state tooltips and dependencies computed by Lean. The homepage builds
both panes from [Conjunction.lean](../examples/conjunction/Conjunction.lean).
Keep it to a single documented theorem. Pages checks that the source pane
matches the downloadable file and only the web output offers hovers.

Keep links relative in Markdown so they
work both on GitHub and under the Pages project path. Add new guides to
the [index](README.md) and [site navigation](../site/build.mjs).

The [Pages workflow](../.github/workflows/pages.yml) builds the site for
pull requests. To publish from `main`, select **GitHub Actions** in
**Settings → Pages → Build and deployment**. Pushes to `main` and manual
runs on that branch deploy `out/site/`. For publishing your own Myne book,
see [Publish a Myne project](publishing.md).

## Package Myne

Run [Myne packages](../.github/workflows/release.yml) manually to build
and test all five archives without uploading them. The workflow runs the
extracted executable on the homepage example and checks its HTML, math
assets and TeX output. On `main` it also installs and tests the Homebrew tap.
Keep the KaTeX URL and checksum in [the formula](../Formula/myne.rb)
in sync with [the embed script](../tools/embed_katex.py).

Only pushing a new stable `vMAJOR.MINOR.PATCH` tag on the current tip of
`main` publishes a release. The workflow uploads the archives and
`SHA256SUMS` to GitHub Releases, commits the versioned URLs and checksums
to the tap, updates [Downloads](downloads.md) and dispatches Pages.
The publishing job needs permission to write to `main` and run Pages.
If the branch advances during publication, check the release before
retrying. The workflow never force-pushes.

## VS Code extension

The [Myne KaTeX Preview extension](../vscode-extension/README.md) renders
math beside Lean, Markdown and LaTeX source files. The packaged extension
works offline. In `vscode-extension/`, run `npm run prepare-assets` to build
browser assets from the KaTeX submodule, then `vsce package` to create a VSIX.
