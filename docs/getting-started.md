# Getting started

For Homebrew and Windows, see [Downloads](downloads.md). If Myne is
already on your path, use `myne` in place of `./bin/myne` below.

## Build Myne

Install Git, Make, Python 3.9 or newer and a C99 compiler. From a terminal, run

```sh
git clone --recurse-submodules https://github.com/James-Oswald/Myne.git
cd Myne
make
```

For an existing checkout, run `git submodule update --init --recursive` before
`make`. The first build downloads a pinned KaTeX archive and checks its SHA-256
digest. Myne embeds the scripts, styles and fonts in the executable.
Generated sites work offline.

On Windows, use a native MinGW-w64 environment such as MSYS2 UCRT64 with GCC
and Make. The executable is `bin/myne.exe`.

## Preview a theorem

```sh
./bin/myne -i examples/showcase -f html --serve
```

Open the URL printed in the terminal and follow **Completeness**.
The final corollary links both directions of the equivalence. Try
**Hide proofs** to keep the Lean statements and fold each proof to `by ...`.
Use **Hide Lean code** to read the mathematical argument by itself, or edit
[Logic.lean](../examples/showcase/Chapters/Logic.lean) and save to refresh
the preview. Press Ctrl+C to stop the server.

![Soundness and completeness for classical natural deduction](../site/adequacy.png)

## Start a project

Create a directory named `book` and put these two files inside it.
First, tell Myne where to start in `book/myne.toml`.

```toml
root = "main.lean"
```

Write a title and a theorem in `book/main.lean`. The module comment gives
the document its title. The doc comment describes the theorem below it.

```lean
/-! # Small sums -/

/--
@name Adding zero
@nl Adding zero on the right leaves a natural number unchanged.
@formula n + 0 = n
-/
theorem add_zero_example (n : Nat) : n + 0 = n := Nat.add_zero n
```

From the Myne checkout, run `./bin/myne -i book` and open
`book/out/html/index.html`. The default build reads source text. To check the
proof, run `lean book/main.lean` with Lean installed, or use `lake build` in
a Lake project.

## Produce a PDF

With `latexmk` and a LaTeX distribution such as TeX Live on your path, run

```sh
./bin/myne -i book -f both --pdf
```

The generated `book/out/tex/main.tex` and `main.pdf` sit alongside one
another. The HTML links to the PDF. To build only the TeX source tree, use
`-f tex` without `--pdf`.

Next, [add chapters and references](authoring.md) or
[configure the web view](configuration.md#web-options).
