"""Compare warm CLI timings and exact output trees before/after a pruning change.

Build and save the baseline executable, build the candidate with the same
compiler and flags, then run:
    python3 tools/benchmark_dependency_pruning.py /path/to/base bin/myne

This measures HTML + TeX source generation, not PDF/latexmk or elaboration.
An optional --project PATH adds a real project without embedding its content.
"""
from __future__ import annotations

import argparse
import hashlib
from pathlib import Path
import statistics
import subprocess
import tempfile
import time

REPO = Path(__file__).resolve().parents[1]


def make_chain(path: Path, unused: int, retained: int) -> None:
    """A valid Lean chapter with one unused and one theorem-reachable chain."""
    path.mkdir()
    lines = ["/-! # Dependency workload -/", "/--", "@capture block",
             "@nl A synthetic chain of natural-number definitions.", "-/"]
    for prefix, count in (("unused", unused), ("retained", retained)):
        for i in range(count):
            body = "0" if i == 0 else f"{prefix}_{i - 1:04d}"
            lines.append(f"def {prefix}_{i:04d} : Nat := {body}")
    last = f"retained_{retained - 1:04d}"
    lines.extend([f"theorem anchor : {last} = {last} := rfl", "--myne:end"])
    (path / "main.lean").write_text("\n".join(lines) + "\n", encoding="utf-8")
    (path / "document.tex").write_text(
        r"\documentclass{article}" "\n"
        r"\begin{document}" "\n"
        r"\input{main.lean}" "\n"
        r"\end{document}" "\n",
        encoding="utf-8",
    )
    (path / "myne.toml").write_text(
        'root = "main.lean"\nformat = "both"\ntexRoot = "document.tex"\n', encoding="utf-8"
    )


def run(binary: Path, project: Path, dest: Path) -> float:
    start = time.perf_counter()
    result = subprocess.run([str(binary), "-i", str(project), "-f", "both", "-o", str(dest)],
                            cwd=project, capture_output=True, text=True, check=False)
    elapsed = time.perf_counter() - start
    if result.returncode:
        raise RuntimeError(f"{binary.name} could not render {project.name}: {result.stderr}")
    return elapsed


def digest(root: Path) -> dict[str, str]:
    return {str(file.relative_to(root)): hashlib.sha256(file.read_bytes()).hexdigest()
            for file in root.rglob("*") if file.is_file()}


def benchmark(binaries: tuple[Path, Path], project: Path, output: Path, repeat: int) -> None:
    destinations = (output / "baseline", output / "candidate")
    for binary, dest in zip(binaries, destinations):
        run(binary, project, dest)  # Warmup; both then have an existing output tree.
    first, second = map(digest, destinations)
    if first != second:
        changed = sorted(name for name in first.keys() | second.keys()
                         if first.get(name) != second.get(name))
        raise RuntimeError(f"Output differs in {project.name}: {', '.join(changed)}")
    samples: list[list[float]] = [[], []]
    for i in range(repeat):
        # Alternate order to reduce filesystem and thermal bias.
        for kind in ((0, 1) if i % 2 == 0 else (1, 0)):
            samples[kind].append(run(binaries[kind], project, destinations[kind]))
    before, after = map(statistics.median, samples)
    print(f"{project.name}: median {before:.4f}s -> {after:.4f}s "
          f"({before / after:.2f}x), {len(first)} byte-identical files", flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--project", type=Path, action="append", default=[])
    parser.add_argument("--repeat", type=int, default=7)
    parser.add_argument("--unused", type=int, default=450)
    parser.add_argument("--retained", type=int, default=200)
    args = parser.parse_args()
    if args.repeat < 1 or args.unused < 0 or args.retained < 1:
        parser.error("repeat and retained must be positive; unused must be nonnegative")
    binaries = args.baseline.resolve(), args.candidate.resolve()
    with tempfile.TemporaryDirectory(prefix="myne-bench-") as temp:
        root = Path(temp)
        chain = root / "synthetic-dependencies"
        make_chain(chain, args.unused, args.retained)
        projects = [REPO / "examples" / "showcase", REPO / "examples" / "thesis", chain]
        projects.extend(path.resolve() for path in args.project)
        for i, project in enumerate(projects):
            benchmark(binaries, project, root / f"case-{i}", args.repeat)


if __name__ == "__main__":
    main()
