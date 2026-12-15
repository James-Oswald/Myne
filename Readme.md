# Myne

Write mathematics in Lean 4 doc comments and LaTeX. Myne turns the same
source into a static website and a printable document.

## Try it

You'll need Git, Make, Python 3.9+ and a C compiler. The first build downloads
KaTeX. You can preview the HTML without installing Lean or LaTeX.

```sh
git clone --recurse-submodules https://github.com/James-Oswald/Myne.git
cd Myne
make
./bin/myne -i examples/showcase -f html --serve
```

Open the URL Myne prints to explore [soundness and completeness for
classical natural deduction](examples/showcase/Chapters/Logic.lean).
With Lean installed, add `--lean-analysis` to inspect types and proof states.

![A formula is derivable exactly when it holds in every model of the assumptions.](site/adequacy.png)

[Website](https://james-oswald.github.io/Myne/) · [Documentation](docs/README.md) · [Example project](examples/showcase)
