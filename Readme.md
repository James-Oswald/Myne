# <img src="site/myne.svg" width="42" height="42" align="absmiddle" alt=""> Myne

Write mathematics in Lean 4 doc comments and LaTeX. Myne turns the same
source into a static website and a printable document.

## Try it

[Install Myne with Homebrew or on Windows](https://james-oswald.github.io/Myne/docs/downloads.html).
To build from source, use Git, Make, Python 3.9+ and a C compiler. The first
build downloads KaTeX. You can preview the HTML without installing Lean or LaTeX.

```sh
git clone --recurse-submodules https://github.com/James-Oswald/Myne.git
cd Myne
make
./bin/myne -i examples/showcase -f html --serve
```

Open the URL Myne prints and choose **Completeness** to see how
[the Lean proof](examples/showcase/Chapters/Logic.lean) appears beside
its explanation.

![A formula is derivable exactly when it holds in every model of the assumptions.](site/adequacy.png)

With Lean installed, add `--lean-analysis` to the preview command.
In **Natural deduction**, expand the arrow after `have h` in `swapConj`.
Hover over `h`, then over `⋏` in its type to inspect the conjunction.

[Website](https://james-oswald.github.io/Myne/) · [Documentation](docs/README.md) · [Example project](examples/showcase)
