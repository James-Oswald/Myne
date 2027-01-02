# Experimental DistriLake prebuild

[DistriLake](https://github.com/ScienceGradient/DistriLake) builds a Lean project
across peer machines. Myne still uses its own Lean elaboration workers for
hover, tactic state, and dependency extraction. The adapter therefore replaces
only the prerequisite `lake build`, not the full-analysis engine. Normal
`myne`, `-a0`, watch mode and existing CI remain unchanged.

## Install (Linux, Python 3.11+)

Build Myne normally and install the external Rust compiler from this pinned
DistriLake revision (Apache-2.0). No installation or network connection is
triggered by an ordinary Myne build.

```sh
git clone https://github.com/ScienceGradient/DistriLake.git
cd DistriLake
git checkout b2926fb373bd81bab31dd52b097e6163358bde01
# Apply the compatibility patch from the Myne checkout before compiling.
git apply /path/to/myne/tools/distrilake-lean-ir.patch
git apply /path/to/myne/tools/distrilake-library-srcdir.patch
cargo build --release --locked --manifest-path distrilake-rs/Cargo.toml -p dlake-cli
export PATH="$PWD/distrilake-rs/target/release:$PATH"
```

The patch transfers `.ir` and `.ir.sig` (and their cached hashes), in addition
to the upstream bundle, for Lean module-system files. Without them a distributed
build can report success while the peer's subsequent Lake build is out of date.
A second compatibility patch respects per-library `srcDir` relative to the package source directory when all libraries share the same resolved root. It refuses differing roots instead of silently constructing the wrong DAG.

Use a fresh `.dlake` profile and fresh build snapshot when switching from an
unpatched version: old bundle maps cannot be assumed to include these files.

## Compare on one machine

Prepare the same trusted project's exact dependency cache first, for example
`lake exe cache get` for a Mathlib project with that command. Use a disposable
checkout to avoid touching author build products. Keep source revision, Lean
version, dependency pins, CPU allocation, and Myne worker count identical.

```sh
python3 tools/lean_build.py --project /path/to/copy --backend lake \
  --output /path/to/lake-result --no-cache --workers 1

python3 tools/lean_build.py --project /path/to/copy --backend distrilake \
  --local-peers 2 --slots 4 --output /path/to/dlake-result --no-cache --workers 1
```

For a cold project build, start with an empty **project** `.lake/build` for
both runs (keep the dependency packages and their artifacts). Do not delete a
working author's build; use separate disposable snapshots, or move the build
directory out of the disposable checkout. Reuse each backend's own snapshot
for incremental and no-op rebuilds. Use a new output directory or `--no-cache`
to compare uncached Myne analysis. Remove `--no-cache` to explicitly evaluate
Myne's cache separately. The local mode uses peers bound only to loopback, all
sharing one disk as a single supernode. It measures scheduling and process
costs, **not** speedup from adding more machines. It initially profiles the DAG
with equal costs (`--no-cost`); this is not the paper's measured-cost scheduler.

Both backends then run `lake --no-build build` to assert that the default
project targets are current. This is an artifact/trace freshness check, not
an independent proof audit. If DistriLake or the freshness check fails, do not
silently rebuild with Lake or publish the output. The adapter runs the same
`myne -A -f both` (HTML with full analysis and TeX source) afterward; use the
normal PDF toolchain separately if needed. `--compile-only` skips Myne for a
compile-specific experiment. Each stage writes elapsed wall time, accumulated
child CPU time, and exit status to a private run directory under
`.lake/myne-distrilake`; logs contain project material, so do not publish them.

## Use an existing trusted cluster

Synchronize the exact project, dependency build records and `.dlake` file to
all designated peers using your own authorized transport. First profile an
identical project (upstream `distrilake profile` with measured costs if
available; see upstream's interface guide). Configure each peer with its own
ID, absolute `lean_project`, `lean` binary, `lean_dag`, and `worker_addr` list.
On all non-rendering peers, start `distrilake check config.toml && distrilake
build config.toml`. On the rendering peer:

```sh
python3 tools/lean_build.py --project /path/to/copy --backend distrilake \
  --peer-config /path/to/config.toml --output /path/to/preview --no-cache
```

The adapter does not provision machines, transmit source code to a third-party
service, or open any public endpoint. The upstream protocol is unencrypted;
only use a trusted local/private network or encrypted transport chosen by the
operator. External peer configs are explicit authorization to connect to those
peers; keep private source and build artifacts on authorized machines. A peer
failure is a build failure. Do not use this as the sole release gate: retain
ordinary Lake CI and any separate axiom/checker policies. DistriLake supports
Lean-library targets, not arbitrary Lake executable/test/custom targets; the
freshness check catches unsupported targets instead of hiding them.

### Memory-constrained full analysis

For large projects, `--workers 1 --fresh-workers` restarts the Myne Lean helper after every analyzed file. It is equivalent to direct `myne -A -j 1 --fresh-lean-workers`, and does not lower the analysis level. It trades startup time for reduced retained worker memory; it does not guarantee that an unusually large individual file fits in memory. Use the same option for both benchmark arms. This mode is one-shot only and normal Myne behavior remains unchanged.
