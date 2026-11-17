#!/usr/bin/env python3
"""Experiment runner: configurations x instance sets x seeds, with timeouts.

  run.py GRID.toml [--solver PATH] [--jobs N] [--timeout S] [--limit N]
                   [--solved-in CSV] [--out CSV] [--raw DIR] [--any-build]
                   [--dry-run] [--quiet]

(C21, 17 Nov: AccuSolver, the prototype of part 1, is retired; its code is at the git
tag accusolver-last. A grid's [configs] are AccuSolver's switches and need its
binary; the MaxACDC fork and the other solvers run as [external.NAME] entries,
described below.)

A grid file names the configurations (AccuSolver switches), the instance sets
(glob patterns, with extra switches such as --format=maxcut) and the
local-search seeds:

    name = "smoke"
    timeout = 10                     # seconds per run, wall clock
    seeds = [1, 2]                   # --ls-seed values, used by configurations with --ls
    optima = "../data/optima.csv"    # optional: known optima

    [configs]
    baseline = "--ls"
    prune = "--ls --value=jw --prune"

    [sets.examples]
    files = ["tests/data/*.wcnf"]

    [sets.cut]
    files = ["tests/data/triangle.mc"]
    options = "--format=maxcut"

Relative paths are relative to solver/. Each run's output goes to the raw
folder (default results/raw/NAME/, ignored by git). Its "c stats" line becomes
one row of the CSV file (default results/NAME.csv), together with the set, the
configuration, the seed, the status, the wall time, the CPU and the OS.

The runner passes the timeout to AccuSolver as --time-limit, so a run that
reaches it stops itself and still reports its statistics: the nodes, the
closed fraction of the search space (progress) and the best cost found. It is
recorded as TIMEOUT. A run that is still going GRACE seconds later is killed,
and also recorded as TIMEOUT, without statistics. A run that exits with an
error is recorded as ERROR.

With --solved-in, only the instances that some run of an earlier CSV file
solved are run: a first stage with few configurations finds the instances
worth comparing, and a second stage runs the others on them.

External solvers (T20) are given in [external.NAME] tables, which may replace
[configs]. Each gives a command line, to which the runner appends the instance
in the 2022 WCNF format: "command" for every instance, or "weighted" and
"unweighted" for the two kinds. A solver given only one of the two runs only
on that kind. An instance is unweighted when all its soft clauses have
weight 1.

    [external.wmaxcdcl]
    command = "external/wmaxcdcl-2026/src/WMaxCDCL2026/bin/wmaxcdcl -verb=0"

    [external.maxcdcl]
    unweighted = "external/maxcdcl-2026/src/MaxCDCL2026/bin/maxcdcl"

With input = "original", the solver gets the instance file as it is instead,
for example an edge list for BiqCrunch (tools/biqcrunch.py).

A relative path to the executable is relative to solver/. Instances in other
formats (old WCNF, CNF, Max-Cut edge lists) are converted once, with wcnf.py,
into the folder given by --converted (default data/converted/), under their
path in the repository. An external run has no time limit of its own: at the
timeout the runner sends SIGTERM, so that the solver can print its best
solution, and SIGKILL GRACE_EXTERNAL seconds later. Its status is its "s"
line, whatever the exit code, and its cost is the last "o" line. The runner
computes the score from the cost, and for Max-Cut input the cut.

Checks: on each instance, every run that reports an optimum must report the
same cost, no run that stops at the time limit may report a lower cost, and
every run that finishes must agree on whether the hard clauses are
satisfiable. The optima file, a CSV with the columns instance, field and
value, gives known values: for example the field "cut" of a Max-Cut instance.
Its instance paths are relative to the folder of the optima file, and rows
with an empty value are skipped, so the list of sets data/sets.csv serves.
The runner prints a summary per set and configuration and exits with 1 if a
check fails or a run ends with an error.

Timing: runs in parallel (--jobs) share the machine, so their times are
noisier than sequential ones. The runner refuses a solver that is not a
Release build, unless --any-build is given.
"""

import argparse
import csv
import datetime
import glob
import json
import os
import platform
import shlex
import signal
import subprocess
import sys
import time
import tomllib
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path

from wcnf import read, write_wcnf

SOLVER_DIR = Path(__file__).resolve().parents[1]
REPO_DIR = SOLVER_DIR.parent
DEFAULT_SOLVER = SOLVER_DIR / "build" / "release" / "accusolver"  # retired in C21; [configs] need it (tag accusolver-last)
DEFAULT_CONVERTED = REPO_DIR / "data" / "converted"
SOLVED = ("OPTIMUM FOUND", "UNSATISFIABLE")
# Seconds past the timeout before a run is killed. AccuSolver stops itself at the
# timeout and needs this only to finish its current node and print.
GRACE = 10.0
# Seconds between SIGTERM and SIGKILL for an external solver at the timeout.
GRACE_EXTERNAL = 5.0
EXTERNAL_KEYS = ("command", "weighted", "unweighted", "input")

# The first columns of the CSV file; the other "c stats" fields follow in
# sorted order.
FIRST_COLUMNS = ["grid", "set", "instance", "config", "seed", "status", "exit_code", "wall_time",
                 "timeout", "score", "cost", "cut", "time", "nodes", "options", "commit", "build", "cpu",
                 "os", "date"]


@dataclass
class Run:
    set_name: str
    instance: str  # relative to solver/, or absolute if outside it
    config: str
    options: list[str]
    seed: int | None
    # External runs only: the command line, ending with the WCNF file; the
    # format to convert the instance from, if that file is a converted copy;
    # and the weights that turn the cost into a score and a cut.
    command: list[str] | None = None
    convert_format: str | None = None
    total_weight: int = 0
    cut_offset: int | None = None


def display_path(path: str) -> str:
    rel = os.path.relpath(path, SOLVER_DIR)
    return path if rel.startswith(".." + os.sep + "..") else rel


def load_grid(path: Path) -> dict:
    with open(path, "rb") as f:
        grid = tomllib.load(f)
    for key in ("name", "sets"):
        if key not in grid:
            raise ValueError(f"{path}: missing '{key}'")
    if not grid.get("configs") and not grid.get("external"):
        raise ValueError(f"{path}: no [configs] and no [external]")
    for config, spec in grid.get("external", {}).items():
        if not isinstance(spec, dict) or not set(spec) & set(EXTERNAL_KEYS[:3]) or set(spec) - set(EXTERNAL_KEYS):
            raise ValueError(f"{path}: [external.{config}] needs a command line and only the keys "
                             f"{', '.join(EXTERNAL_KEYS)}")
        if spec.get("input", "wcnf") not in ("wcnf", "original"):
            raise ValueError(f"{path}: [external.{config}] input must be wcnf or original")
    return grid


def is_wcnf_2022(path: str) -> bool:
    """Whether a clause file is in the 2022 WCNF format, which has no "p" line."""
    with open(path) as f:
        for line in f:
            if line.strip() and not line.startswith("c"):
                return not line.startswith("p")
    return True


def external_runs(set_name: str, path: str, set_options: list[str], external: dict,
                  converted: Path) -> list[Run]:
    """The runs of the external solvers on one instance file."""
    fmt = "maxcut" if "--format=maxcut" in set_options else "auto"
    inst = read(path, fmt)
    kind = "weighted" if any(w != 1 for w, _ in inst.soft) else "unweighted"
    wcnf, convert = path, None
    if fmt == "maxcut" or path.endswith(".cnf") or not is_wcnf_2022(path):
        rel = os.path.relpath(path, REPO_DIR)
        if rel.startswith(".."):
            rel = os.path.join("outside", os.path.abspath(path).lstrip(os.sep))
        wcnf, convert = str(converted / (rel + ".wcnf")), fmt
    runs = []
    for config, spec in external.items():
        line = spec.get(kind, spec.get("command"))
        if line is None:
            continue
        command = shlex.split(line)
        if not os.path.isabs(command[0]) and os.sep in command[0]:
            command[0] = str(SOLVER_DIR / command[0])
        original = spec.get("input") == "original"
        runs.append(Run(set_name, display_path(path), config, [], None,
                        command=command + [os.path.abspath(path) if original else wcnf],
                        convert_format=None if original else convert,
                        total_weight=inst.total_soft_weight(), cut_offset=inst.cut_offset))
    return runs


def convert_inputs(runs: list[Run]) -> None:
    """Writes the WCNF copies that the external runs read, once per instance."""
    done = set()
    for run in runs:
        if run.convert_format is None or run.command[-1] in done:
            continue
        target = Path(run.command[-1])
        source = run.instance if os.path.isabs(run.instance) else str(SOLVER_DIR / run.instance)
        if not target.exists() or target.stat().st_mtime < os.path.getmtime(source):
            target.parent.mkdir(parents=True, exist_ok=True)
            with open(target, "w") as f:
                write_wcnf(read(source, run.convert_format), f, (f"converted by run.py from {run.instance}",))
        done.add(run.command[-1])


def plan(grid: dict, limit: int | None, converted: Path = DEFAULT_CONVERTED) -> list[Run]:
    runs = []
    seeds = grid.get("seeds", [1])
    external = grid.get("external", {})
    for set_name, spec in grid["sets"].items():
        files: list[str] = []
        for pattern in spec["files"]:
            matches = sorted(glob.glob(os.path.join(SOLVER_DIR, pattern), recursive=True))
            if not matches:
                raise ValueError(f"set {set_name}: no file matches {pattern}")
            files.extend(m for m in matches if os.path.isfile(m))
        if limit is not None:
            files = files[:limit]
        set_options = shlex.split(spec.get("options", ""))
        for path in files:
            for config, switches in grid.get("configs", {}).items():
                options = set_options + shlex.split(switches)
                for seed in (seeds if "--ls" in options else [None]):
                    seeded = options + ([f"--ls-seed={seed}"] if seed is not None else [])
                    runs.append(Run(set_name, display_path(path), config, seeded, seed))
            if external:
                runs += external_runs(set_name, path, set_options, external, converted)
    return runs


def solved_instances(path: Path) -> set[str]:
    """The instances that some run in an earlier CSV file solved."""
    with open(path, newline="") as f:
        return {row["instance"] for row in csv.DictReader(f) if row["status"] in SOLVED}


def machine() -> dict:
    cpu = platform.processor() or platform.machine()
    if sys.platform == "darwin":
        try:
            cpu = subprocess.run(["sysctl", "-n", "machdep.cpu.brand_string"], capture_output=True,
                                 text=True, check=True).stdout.strip()
        except (OSError, subprocess.CalledProcessError):
            pass
    return {"cpu": f"{cpu} ({os.cpu_count()} cores)", "os": platform.platform()}


def raw_log(raw_dir: Path, run: Run, out: str) -> None:
    name = run.instance.replace(os.sep, "__").lstrip("_")
    seed = "" if run.seed is None else f".s{run.seed}"
    log = raw_dir / run.set_name / f"{name}.{run.config}{seed}.out"
    log.parent.mkdir(parents=True, exist_ok=True)
    log.write_text(out)


def signal_group(proc: subprocess.Popen, sig: int) -> None:
    try:
        os.killpg(proc.pid, sig)
    except ProcessLookupError:
        pass


def execute_external(run: Run, timeout: float, raw_dir: Path) -> dict:
    start = time.monotonic()
    proc = subprocess.Popen(run.command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                            errors="replace", start_new_session=True)
    status = None
    try:
        out, _ = proc.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        status = "TIMEOUT"
        signal_group(proc, signal.SIGTERM)
        try:
            out, _ = proc.communicate(timeout=GRACE_EXTERNAL)
        except subprocess.TimeoutExpired:
            signal_group(proc, signal.SIGKILL)
            out, _ = proc.communicate()
    wall = time.monotonic() - start

    cost = reported = None
    for line in out.splitlines():
        if line.startswith("o "):
            try:
                cost = int(line.split()[1])
            except (IndexError, ValueError):
                pass
        elif line.startswith("s "):
            reported = line[2:].strip()
    if status is None:
        status = reported or "ERROR"
    raw_log(raw_dir, run, out)

    row = {"set": run.set_name, "instance": run.instance, "config": run.config, "seed": "",
           "status": status, "exit_code": proc.returncode, "wall_time": round(wall, 4),
           "options": " ".join(run.command[:-1])}
    if cost is not None:
        row.update(cost=cost, score=run.total_weight - cost)
        if run.cut_offset is not None:
            row["cut"] = row["score"] - run.cut_offset
    return row


def execute(solver: str, run: Run, timeout: float, raw_dir: Path) -> dict:
    if run.command is not None:
        return execute_external(run, timeout, raw_dir)
    instance = run.instance if os.path.isabs(run.instance) else str(SOLVER_DIR / run.instance)
    command = [solver, *run.options, f"--time-limit={timeout:g}", instance]
    start = time.monotonic()
    try:
        proc = subprocess.run(command, capture_output=True, text=True, timeout=timeout + GRACE)
        out, code, status = proc.stdout, proc.returncode, None
    except subprocess.TimeoutExpired as e:
        partial = e.stdout or b""
        out = partial.decode(errors="replace") if isinstance(partial, bytes) else partial
        code, status = None, "TIMEOUT"
    wall = time.monotonic() - start

    stats: dict = {}
    reported = None
    for line in out.splitlines():
        if line.startswith("c stats "):
            stats = json.loads(line[len("c stats "):])
        elif line.startswith("s "):
            reported = line[2:].strip()
    if status is None:
        status = reported if code == 0 and reported else "ERROR"
        if status == "UNKNOWN" and stats.get("time_limit_reached"):
            status = "TIMEOUT"
    raw_log(raw_dir, run, out)

    # The runner's own columns take precedence over the stats fields of the
    # same name ("instance" and "options" there repeat the command line).
    row = {key: value for key, value in stats.items() if key not in ("instance", "options", "status")}
    row.update({"set": run.set_name, "instance": run.instance, "config": run.config,
                "seed": "" if run.seed is None else run.seed, "status": status,
                "exit_code": "" if code is None else code, "wall_time": round(wall, 4),
                "options": " ".join(command[1:-1])})
    return row


def read_optima(path: Path) -> dict[str, tuple[str, int]]:
    """The known optima, keyed by the instance paths that the runs record."""
    optima = {}
    with open(path, newline="") as f:
        for record in csv.DictReader(f):
            if not record.get("value"):
                continue
            instance = display_path(os.path.normpath(os.path.join(path.parent, record["instance"])))
            optima[instance] = (record["field"], int(record["value"]))
    return optima


def check(rows: list[dict], optima: dict[str, tuple[str, int]]) -> list[str]:
    problems = []
    by_instance: dict[str, list[dict]] = {}
    for row in rows:
        by_instance.setdefault(row["instance"], []).append(row)
    for instance, group in by_instance.items():
        finished = [r for r in group if r["status"] in SOLVED]
        if len({r["status"] for r in finished}) > 1:
            problems.append(f"{instance}: runs disagree on satisfiability")
        # C21 (the review's Q2.2): every optimal row counts, seeds included; a dict keyed by the
        # configuration alone kept one seed per configuration, so two seeds could disagree unseen.
        label = lambda r: r["config"] + ("" if r.get("seed") in (None, "") else f" seed {r['seed']}")  # noqa: E731
        optimal = [r for r in finished if r["status"] == "OPTIMUM FOUND"]
        for r in optimal:
            if r.get("cost") is None:
                problems.append(f"{instance}: {label(r)} reports OPTIMUM FOUND without a cost")
        costs = {label(r): r["cost"] for r in optimal if r.get("cost") is not None}
        if len(set(costs.values())) > 1:
            problems.append(f"{instance}: costs differ: {costs}")
        elif costs:
            optimum = next(iter(costs.values()))
            for r in group:
                if r["status"] == "TIMEOUT" and r.get("cost") is not None and r["cost"] < optimum:
                    problems.append(f"{instance}: {r['config']} found cost {r['cost']} below the optimum {optimum}")
        if instance in optima:
            field, value = optima[instance]
            for r in finished:
                if r["status"] == "OPTIMUM FOUND" and r.get(field) != value:
                    problems.append(f"{instance}: {r['config']} reports {field} {r.get(field)}, known {value}")
    for row in rows:
        if row["status"] == "ERROR":
            problems.append(f"{row['instance']}: {row['config']} ended with an error (exit {row['exit_code']})")
    return problems


def summarize(rows: list[dict], configs: list[str], timeout: float) -> str:
    """Per set and configuration: runs, solved, timeouts, PAR-2, and the nodes
    and time on the instances that every configuration solved."""
    lines = [f"{'set':16} {'config':16} {'runs':>5} {'solved':>6} {'timeouts':>8} {'PAR-2 s':>10} "
             f"{'common':>6} {'common nodes':>14} {'common time s':>13}"]
    for set_name in dict.fromkeys(r["set"] for r in rows):
        in_set = [r for r in rows if r["set"] == set_name]
        solved_by = {}
        for r in in_set:
            solved_by.setdefault(r["instance"], {}).setdefault(r["config"], []).append(r["status"] in SOLVED)
        common = {i for i, by in solved_by.items() if all(all(by.get(c, [False])) for c in configs)}
        for config in configs:
            mine = [r for r in in_set if r["config"] == config]
            solved = [r for r in mine if r["status"] in SOLVED]
            par2 = sum(r["wall_time"] if r["status"] in SOLVED else 2 * timeout for r in mine)
            shared = [r for r in mine if r["instance"] in common]
            nodes = sum(r.get("nodes", 0) for r in shared)
            seconds = sum(r["wall_time"] for r in shared)
            lines.append(f"{set_name:16} {config:16} {len(mine):>5} {len(solved):>6} "
                         f"{sum(r['status'] == 'TIMEOUT' for r in mine):>8} {par2:>10.2f} "
                         f"{len(common):>6} {nodes:>14,} {seconds:>13.2f}")
    return "\n".join(lines)


def write_csv(path: Path, rows: list[dict]) -> None:
    extra = sorted({key for row in rows for key in row} - set(FIRST_COLUMNS))
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=FIRST_COLUMNS + extra, extrasaction="ignore")
        writer.writeheader()
        writer.writerows(rows)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("grid", type=Path)
    parser.add_argument("--solver", default=str(DEFAULT_SOLVER))
    parser.add_argument("--jobs", type=int, default=1, help="runs in parallel (default 1)")
    parser.add_argument("--timeout", type=float, help="seconds per run; overrides the grid")
    parser.add_argument("--limit", type=int, help="at most this many instances per set")
    parser.add_argument("--solved-in", type=Path, help="only the instances that some run in this CSV file solved")
    parser.add_argument("--out", type=Path, help="CSV file (default results/NAME.csv)")
    parser.add_argument("--raw", type=Path, help="folder for the output of each run (default results/raw/NAME)")
    parser.add_argument("--converted", type=Path, default=DEFAULT_CONVERTED,
                        help="folder for the WCNF copies that external solvers read (default data/converted)")
    parser.add_argument("--any-build", action="store_true", help="accept a solver that is not a Release build")
    parser.add_argument("--dry-run", action="store_true", help="print the runs and exit")
    parser.add_argument("--quiet", action="store_true", help="no line per finished run")
    args = parser.parse_args(argv)

    grid = load_grid(args.grid)
    name = grid["name"]
    timeout = args.timeout if args.timeout is not None else float(grid.get("timeout", 60))
    runs = plan(grid, args.limit, args.converted)
    if args.solved_in:
        solved = solved_instances(args.solved_in)
        runs = [run for run in runs if run.instance in solved]
    if args.dry_run:
        for run in runs:
            print(run.set_name, run.instance, run.config, " ".join(run.command or run.options))
        print(f"{len(runs)} runs")
        return 0
    convert_inputs(runs)
    if grid.get("configs") and not args.any_build:
        version = subprocess.run([args.solver, "--version"], capture_output=True, text=True).stdout
        if "Release" not in version:
            print(f"run.py: {args.solver} is not a Release build ({version.strip()}); "
                  "use --any-build to run it anyway", file=sys.stderr)
            return 2
    out = args.out or SOLVER_DIR / "results" / f"{name}.csv"
    raw_dir = args.raw or SOLVER_DIR / "results" / "raw" / name
    optima = read_optima(SOLVER_DIR / grid["optima"]) if "optima" in grid else {}
    fixed = {"grid": name, "timeout": timeout, **machine(),
             "date": datetime.datetime.now().isoformat(timespec="minutes")}

    rows: list[dict] = []
    done = 0

    def task(run: Run) -> dict:
        return {**fixed, **execute(args.solver, run, timeout, raw_dir)}

    with ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        for row in pool.map(task, runs):
            rows.append(row)
            done += 1
            if not args.quiet:
                seed = "" if row["seed"] == "" else f" seed {row['seed']}"
                print(f"[{done}/{len(runs)}] {row['set']} {row['instance']} {row['config']}{seed}: "
                      f"{row['status']}, {row['wall_time']:.2f} s", flush=True)

    write_csv(out, rows)
    print(summarize(rows, list(grid.get("configs", {})) + list(grid.get("external", {})), timeout))
    problems = check(rows, optima)
    for problem in problems:
        print("CHECK FAILED: " + problem)
    print(f"{len(rows)} runs written to {display_path(str(out))}")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
