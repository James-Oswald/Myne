# Download Myne

<!-- BEGIN release -->
Myne is available from source. The first binary release will include macOS
and Linux archives for ARM64 and x86-64, and a Windows x64 ZIP.

[Follow releases on GitHub ↗](https://github.com/James-Oswald/Myne/releases)
<!-- END release -->

## Homebrew

On macOS, Linux or [WSL 2](https://docs.brew.sh/Homebrew-on-Linux), add the
Myne tap and install the command-line tool.

```sh
brew tap james-oswald/myne https://github.com/James-Oswald/Myne.git
brew install --HEAD james-oswald/myne/myne
myne --help
```

The `--HEAD` option builds the latest commit on the main branch. To build
without Homebrew, follow [Getting started](getting-started.md#build-myne).

## Native Windows

To build from source, open the [MSYS2 UCRT64](https://www.msys2.org/)
terminal and run

```sh
pacman -S --needed git make python mingw-w64-ucrt-x86_64-gcc
git clone --recurse-submodules https://github.com/James-Oswald/Myne.git
cd Myne
make CC=gcc
./bin/myne.exe --help
```

Copy `bin/myne.exe` to a directory on your Windows `PATH`. Running
Homebrew inside WSL installs the Linux version.

## Try it

Save [Conjunction.lean](../examples/conjunction/Conjunction.lean) and run
the following command in the same directory.

```sh
myne -i Conjunction.lean --serve
```

Open the address Myne prints. With Lean 4 installed, add `--lean-hover`
to inspect types and proof states. Only PDF generation needs a TeX installation.
