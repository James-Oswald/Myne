#!/usr/bin/env python3
"""Experimental, opt-in Lean prebuild + Myne document pipeline.

DistriLake is an external program; nothing is downloaded or started by a normal
Myne invocation. Build failures are deliberately not hidden by a Lake fallback.
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import resource
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import tomllib


def positive(value: str) -> int:
    number = int(value)
    if number < 1:
        raise argparse.ArgumentTypeError("must be positive")
    return number


def executable(name: str) -> str:
    result = shutil.which(name)
    if result is None:
        raise ValueError(f"executable not found: {name}")
    return str(Path(result).absolute())


def run_stage(name: str, commands: list[list[str]], cwd: Path, timeout: float,
              timings: dict, log_dir: Path) -> None:
    """Run commands concurrently, terminate all owned process groups on failure."""
    start = time.monotonic()
    before = resource.getrusage(resource.RUSAGE_CHILDREN)
    processes: list[tuple[subprocess.Popen, object]] = []
    status = 1
    try:
        for index, cmd in enumerate(commands, 1):
            log = (log_dir / f"{name}-{index}.log").open("wb")
            try:
                process = subprocess.Popen(cmd, cwd=cwd, stdout=log,
                                           stderr=subprocess.STDOUT, start_new_session=True)
            except BaseException:
                log.close()
                raise
            processes.append((process, log))
        while True:
            results = [process.poll() for process, _ in processes]
            if any(rc not in (None, 0) for rc in results):
                raise RuntimeError(f"{name} failed; see {log_dir}")
            if all(rc == 0 for rc in results):
                status = 0
                break
            if time.monotonic() - start >= timeout:
                raise TimeoutError(f"{name} exceeded {timeout:g}s; see {log_dir}")
            time.sleep(0.05)
    finally:
        if status:
            for process, _ in processes:
                # A failed launcher may have left child Lean/Lake processes alive.
                try:
                    os.killpg(process.pid, signal.SIGTERM)
                except ProcessLookupError:
                    pass
            for process, _ in processes:
                try:
                    process.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    try:
                        os.killpg(process.pid, signal.SIGKILL)
                    except ProcessLookupError:
                        pass
                    process.wait()
        for _, log in processes:
            log.close()
        after = resource.getrusage(resource.RUSAGE_CHILDREN)
        timings[name] = {"wall_seconds": round(time.monotonic() - start, 3),
                         "child_cpu_seconds": round((after.ru_utime + after.ru_stime) -
                                                    (before.ru_utime + before.ru_stime), 3),
                         "exit_status": status}
        print(f"{name}: {timings[name]['wall_seconds']:.3f}s ({'ok' if not status else 'failed'})", flush=True)


def load_config(path: Path, project: Path, lean: str) -> dict:
    """A config must refer to the very project and Lean binary Myne will use."""
    with path.open("rb") as stream:
        config = tomllib.load(stream)
    configured_project = Path(config["lean_project"])
    if not configured_project.is_absolute() or configured_project.resolve() != project:
        raise ValueError("DistriLake lean_project must be the absolute Myne project path")
    configured_lean = Path(config.get("lean", ""))
    if not configured_lean.is_absolute() or configured_lean.resolve() != Path(lean).resolve():
        raise ValueError("DistriLake config must name the absolute Lean binary used by Myne")
    return config


def free_ports(count: int) -> list[int]:
    # Hold the ports until all numbers are unique; check catches a bind race.
    sockets = []
    try:
        for _ in range(count):
            sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            sockets.append(sock)
            sock.bind(("127.0.0.1", 0))
        return [sock.getsockname()[1] for sock in sockets]
    finally:
        for sock in sockets:
            sock.close()


def local_configs(project: Path, state: Path, run_dir: Path, peers: int, slots: int,
                  lean: str, dlake: str, stage) -> list[Path]:
    if peers > slots:
        raise ValueError("local peers cannot exceed total compile slots")
    if slots > len(os.sched_getaffinity(0)):
        raise ValueError("local slots exceed CPUs available to this process")
    # This mode is a single-host shared-disk supernode, not a distributed-network benchmark.
    # All peers start from the same persisted graph/bundle snapshot; each writes a separate file.
    seed = state / "local.dlake"
    if not seed.is_file():
        stage("profile", [[dlake, "profile", str(project), "--no-cost", "--out", str(seed),
                           "--lean", lean]])
    ports = free_ports(peers)
    addresses = [f"127.0.0.1:{port}" for port in ports]
    configs = []
    for index in range(peers):
        graph = run_dir / f"peer-{index+1}.dlake"
        shutil.copyfile(seed, graph)
        config = run_dir / f"peer-{index+1}.toml"
        jobs = slots // peers + (index < slots % peers)
        text = [f"id = {index+1}", f"n = {jobs}", f"worker_addr = {json.dumps(addresses)}",
                f"lean_project = {json.dumps(str(project))}", f"lean_dag = {json.dumps(str(graph))}",
                f"lean = {json.dumps(lean)}", f"save_trace = {json.dumps(str(run_dir / f'peer-{index+1}.dtrace'))}"]
        if peers > 1:
            text.append(f"supernode = {json.dumps([list(range(1, peers+1))])}")
        config.write_text("\n".join(text) + "\n", encoding="utf-8")
        configs.append(config)
    return configs


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project", required=True, type=Path)
    parser.add_argument("--backend", choices=("lake", "distrilake"), default="lake")
    parser.add_argument("--myne", default=str(Path(__file__).resolve().parents[1] / "bin/myne"))
    parser.add_argument("--distrilake", default="distrilake")
    parser.add_argument("--peer-config", type=Path,
                        help="This node's existing config; launch the other trusted peers separately.")
    parser.add_argument("--local-peers", type=positive, default=1, help="Loopback shared-disk peers.")
    parser.add_argument("--slots", type=positive, default=2, help="Total slots across local peers.")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--format", choices=("html", "both"), default="both")
    parser.add_argument("--workers", type=int, choices=(1, 2), default=2)
    parser.add_argument("--no-cache", action="store_true", help="Disable Myne analysis cache, not dependency cache.")
    parser.add_argument("--fresh-workers", action="store_true", help="Restart the Myne worker for each file; requires --workers 1.")
    parser.add_argument("--timeout", type=positive, default=1800, help="Per-stage timeout, seconds.")
    parser.add_argument("--compile-only", action="store_true", help="Stop after checked Lean build (for benchmarks).")
    a = parser.parse_args(argv)
    if a.fresh_workers and a.workers != 1:
        parser.error("--fresh-workers requires --workers 1")
    if sys.platform != "linux":
        parser.error("experimental adapter currently requires Linux")
    try:
        project = a.project.resolve(strict=True)
        if not (project / "lakefile.toml").is_file() and not (project / "lakefile.lean").is_file():
            raise ValueError("project has no Lake configuration")
        if a.backend == "lake" and a.peer_config:
            raise ValueError("--peer-config requires --backend distrilake")
        if a.peer_config and a.local_peers != 1:
            raise ValueError("--peer-config and multiple --local-peers are mutually exclusive")
        output = a.output.resolve()
        if output == project or project.is_relative_to(output):
            raise ValueError("output may not be the project root or an ancestor")
        # Resolve executables in the caller's environment. Use the selected project's actual
        # Lean binary (not an elan shim) to keep DistriLake and Lake on the same toolchain.
        lake = executable("lake")
        myne = executable(a.myne) if not a.compile_only else None
        # No dependency preparation is implicit: prebuild packages before timing.
        state = project / ".lake" / "myne-distrilake"
        state.mkdir(parents=True, exist_ok=True, mode=0o700)
        run_dir = Path(tempfile.mkdtemp(prefix=f"{a.backend}-", dir=state))
        print(f"Logs: {run_dir}", flush=True)
        timings = {"backend": a.backend, "analysis": "full (-A)", "stages": {}}
        def stage(name, commands):
            run_stage(name, commands, project, a.timeout, timings["stages"], run_dir)
        try:
            pending_seed = None
            if a.backend == "lake":
                stage("compile", [[lake, "build"]])
            else:
                dlake = executable(a.distrilake)
                lean = subprocess.check_output([lake, "env", "lean", "--print-prefix"], cwd=project,
                                               text=True, timeout=a.timeout).strip() + "/bin/lean"
                if not Path(lean).is_file():
                    raise ValueError("cannot locate actual Lean binary from lake env")
                if a.peer_config:
                    configs = [a.peer_config.resolve(strict=True)]
                    load_config(configs[0], project, lean)
                else:
                    configs = local_configs(project, state, run_dir, a.local_peers, a.slots, lean, dlake, stage)
                stage("mesh-check", [[dlake, "check", str(config)] for config in configs])
                stage("compile", [[dlake, "build", str(config)] for config in configs])
                if not a.peer_config:
                    # Persist only a completed snapshot. All peers must have the same bundle map.
                    graphs = [run_dir / f"peer-{i+1}.dlake" for i in range(a.local_peers)]
                    first = json.loads(graphs[0].read_text())
                    if any(json.loads(p.read_text()) != first for p in graphs[1:]):
                        raise RuntimeError("peers disagree about completed build snapshot")
                    temp = run_dir / "local.dlake"
                    shutil.copyfile(graphs[0], temp)
                    pending_seed = temp
            # Verify current Lake artifacts; never time an unreported ordinary rebuild as DistriLake.
            stage("lake-current", [[lake, "--no-build", "build"]])
            if pending_seed is not None:
                os.replace(pending_seed, state / "local.dlake")
            if not a.compile_only:
                cmd = [myne, "-i", str(project), "-A", "-f", a.format, "-j", str(a.workers), "-o", str(output)]
                if a.no_cache:
                    cmd.append("--no-cache")
                if a.fresh_workers:
                    cmd.append("--fresh-lean-workers")
                stage("analysis-and-render", [cmd])
            return 0
        finally:
            (run_dir / "timings.json").write_text(json.dumps(timings, indent=2) + "\n")
    except (OSError, ValueError, KeyError, RuntimeError, TimeoutError, subprocess.SubprocessError) as exc:
        print(f"lean_build: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
