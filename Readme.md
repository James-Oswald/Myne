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
./bin/myne -i examples/triangle --serve
```

Open the URL Myne prints. Try editing [the Lean source](examples/triangle/main.lean)
and saving it to refresh the preview.

![Myne renders ten dots in four rows, the sum 1 + 2 + 3 + 4 = 10, and its Lean proof.](site/ten-dots.png)

[Website](https://james-oswald.github.io/Myne/) · [Documentation](docs/README.md) · [Example project](examples/showcase)
