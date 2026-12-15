"""Package a native Myne build, or prepare the tap and docs for a tagged release."""

import argparse
import hashlib
from pathlib import Path
import platform
import re
import shutil
import subprocess
import tempfile


REPO = "https://github.com/James-Oswald/Myne"
DIST = Path("out/dist")
TARGETS = {
    "macos-arm64": ("macOS", "Apple silicon"),
    "macos-x86_64": ("macOS", "Intel"),
    "linux-arm64": ("Linux", "ARM64"),
    "linux-x86_64": ("Linux", "x86-64"),
    "windows-x86_64": ("Windows", "x64"),
}


def archive_name(target):
    return f"myne-{target}" + (".zip" if target.startswith("windows") else ".tar.gz")


def pack(target):
    system = platform.system().lower().replace("darwin", "macos")
    arch = platform.machine().lower().replace("aarch64", "arm64").replace("amd64", "x86_64")
    if target != f"{system}-{arch}":
        raise SystemExit(f"Refusing to label {system}-{arch} as {target}")
    windows = system == "windows"
    binary = "myne.exe" if windows else "myne"
    DIST.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        stage = root / "package"
        stage.mkdir()
        shutil.copy2(Path("bin") / binary, stage / binary)
        for vendor in ("katex", "stringzilla"):
            shutil.copyfile(Path("vendor") / vendor / "LICENSE", stage / f"LICENSE-{vendor}")
        name = DIST / f"myne-{target}"
        archive = shutil.make_archive(str(name), "zip" if windows else "gztar", stage)

        # Run the shipped executable away from the checkout and build toolchain.
        unpacked = root / "unpacked"
        shutil.unpack_archive(archive, unpacked)
        shutil.copyfile("examples/conjunction/Conjunction.lean", root / "main.lean")
        subprocess.run([unpacked / binary, "-i", "main.lean", "-f", "both"], cwd=root, check=True)
        html = root / "out/html"
        if ("swapAnd" not in (html / "index.html").read_text(encoding="utf-8")
                or not (html / "katex/katex.min.js").is_file()
                or not (root / "out/tex/main.tex").is_file()):
            raise SystemExit("Packaged Myne failed its document check")
        print(archive)


def replace_block(path, start, end, contents):
    before, rest = path.read_text().split(start + "\n")
    _, after = rest.split(end)
    return before + start + "\n" + contents + "\n" + end + after


def prepare(tag):
    if not re.fullmatch(r"v(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)", tag):
        raise SystemExit("Expected a stable vMAJOR.MINOR.PATCH tag")
    formula = Path("Formula/myne.rb")
    docs = Path("docs/downloads.md")
    version = tag[1:]
    last = re.search(r'^  version "([0-9.]+)"$', formula.read_text(), re.MULTILINE)
    if last and tuple(map(int, version.split("."))) <= tuple(map(int, last[1].split("."))):
        raise SystemExit("The release must be newer than the current Homebrew version")

    base = f"{REPO}/releases/download/{tag}"
    hashes = {}
    links = [f"[Myne {version} release notes]({REPO}/releases/tag/{tag}) · "
             f"[SHA-256 checksums]({base}/SHA256SUMS)", "",
             "| Platform | Processor | Download |", "| --- | --- | --- |"]
    for target, (system, arch) in TARGETS.items():
        name = archive_name(target)
        data = (DIST / name).read_bytes()
        if not data:
            raise SystemExit(f"Empty archive: {name}")
        hashes[name] = hashlib.sha256(data).hexdigest()
        links.append(f"| {system} | {arch} | [{name}]({base}/{name}) |")
    links.extend(["", "Extract the archive and place `myne` or `myne.exe` in a directory on your `PATH`."])

    stable = [f'  version "{version}"']
    for system in ("macos", "linux"):
        stable.append(f"  on_{system} do")
        for arch, cpu in (("arm64", "arm"), ("x86_64", "intel")):
            name = archive_name(f"{system}-{arch}")
            stable.extend([f"    on_{cpu} do", f'      url "{base}/{name}"',
                           f'      sha256 "{hashes[name]}"', "    end"])
        stable.append("  end")
    updated_formula = replace_block(formula, "  # BEGIN stable", "  # END stable", "\n".join(stable))
    updated_docs = replace_block(docs, "<!-- BEGIN release -->", "<!-- END release -->", "\n".join(links))
    formula.write_text(updated_formula)
    docs.write_text(updated_docs.replace("brew install --HEAD ", "brew install "))
    (DIST / "SHA256SUMS").write_text("".join(f"{digest}  {name}\n" for name, digest in hashes.items()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(required=True)
    commands.add_parser("pack").add_argument("target", choices=TARGETS)
    commands.add_parser("prepare").add_argument("tag")
    args = parser.parse_args()
    if hasattr(args, "target"):
        pack(args.target)
    else:
        prepare(args.tag)
