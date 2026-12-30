# Publish a Myne project

This workflow builds the project in `book/` and publishes it to GitHub Pages.
Replace `book` with your project folder. Enable GitHub Pages with **GitHub
Actions** as the publishing source in repository settings.

```yaml
name: Publish Myne site

on:
  push:
    branches: [main]

permissions:
  contents: read

jobs:
  build:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v6
      - uses: James-Oswald/Myne/.github/actions/build-myne@main
        with:
          project-directory: book
          upload-pages-artifact: true

  deploy:
    needs: build
    runs-on: ubuntu-latest
    permissions:
      pages: write
      id-token: write
    environment:
      name: github-pages
      url: ${{ steps.deployment.outputs.page_url }}
    steps:
      - id: deployment
        uses: actions/deploy-pages@v5
```

The generated directory can also be passed to another host's upload or deploy
action through `steps.<build-step-id>.outputs.site-directory`. GitHub Pages
requires `pages: write` and `id-token: write` on the deployment job. See
[GitHub's Pages workflow
guide](https://docs.github.com/en/pages/getting-started-with-github-pages/using-custom-workflows-with-github-pages).

## Action inputs and outputs

Use the [Myne build action](../.github/actions/build-myne/action.yml) in a
workflow to compile a project into static HTML. It checks out and builds Myne,
then provides the generated site's absolute path as the `site-directory`
output. Set `upload-pages-artifact: true` to upload that directory for GitHub
Pages. Set `project-directory` to the folder containing your Myne project.
Optionally set `config-file` (relative to that folder) and `output-directory`
(relative to the repository workspace, default `out`). The HTML is written to
`<output-directory>/html`.

To include a PDF, set `build-pdf: true` and `tex-main-file` to the main TeX
file Myne generates (for example, `Final.tex`). The action generates HTML and
TeX together, compiles the TeX with a prebuilt TeX Live container, copies the
PDF into the HTML site, fixes the PDF links, and exposes its path as
`pdf-file`. The PDF is included when `upload-pages-artifact` is true. The TeX
container is downloaded on the runner. TeX packages are not installed with
`apt-get` on each build. PDF builds require an Ubuntu runner with Docker and
an output directory inside the workspace.

Set `lean-analysis` to a [level from 0 to 3](analysis.md#choose-the-analysis-mode).
For example, `'2'` adds recursive hovers to the main text and `'3'` includes
appendices and formula hovers. The existing value `true` selects level 1.
Omitting the input or using `false` keeps the project settings. Use `'0'` to
force a source-only build. You can still enable just one feature with
`lean-hover: true` or `elaborated-deps: true`. For builds that use Lean,
install the project’s Lean toolchain and build its imported modules first.

```yaml
- uses: James-Oswald/Myne/.github/actions/build-myne@main
  with:
    project-directory: src
    output-directory: myne-out
    build-pdf: true
    tex-main-file: Final.tex
    lean-analysis: '1'
    upload-pages-artifact: true
```
