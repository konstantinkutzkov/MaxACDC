#!/usr/bin/env python3
"""Exactness harness: run AccuSolver against brute force on random small instances.

  fuzz.py [--count 200] [--seed 1] [--config ARGS ...] [--solver CMD] [...]

The harness runs every instance under every configuration. By default the
configurations are the lines of tools/fuzz_configs.txt; each is a set of
extra AccuSolver switches. Each run must:
- exit with code 0, or with one of the codes given by --exit-codes (the
  evaluation's solvers, such as the MaxACDC fork, exit with 30 for an optimum
  and 20 for unsatisfiable hard clauses);
- print "s OPTIMUM FOUND" with an optimal assignment, or "s UNSATISFIABLE"
  exactly when the hard clauses are unsatisfiable;
- pass check.py: a valid v line, the hard clauses, an o line matching the
  assignment, and a matching c score.

The instances are random weighted partial Max-k-SAT with up to --max-vars
variables, clause lengths 1-4, weights and hard clauses. With --unweighted,
every soft clause has weight 1, for solvers of unweighted instances such as the
MaxACDC fork (tools/fuzz_configs_maxacdc.txt lists its configurations). With
--max2sat, the instances are Max 2-SAT instead: soft clauses of one or two
literals and no hard clauses. On these, every variable of the fork can get a
pruning constraint, which hard clauses and longer clauses prevent. A few
clauses are deliberately dirty (repeated literals, tautologies, empty
clauses), so that the reader's normalization is exercised too. Instance i of
seed s is drawn from random.Random(s * 1000003 + i), so --seed and --start
reproduce it; --max2sat draws other instances for the same seed.

A failing instance is shrunk while the same kind of failure (timeout, exit,
unsolved or wrong) persists. Shrinking removes clauses, removes literals,
lowers weights, and renumbers the variables. The result is saved to
tests/regressions/, and every later run replays the saved files first.

Known failures (C21): known_failures.txt in the save directory (or the file
given by --known-failures) lists failures that are understood but not fixed,
one per line as "instance file | configuration | reason". Each is run once; it
must still fail, and does not count as a failure then. If it passes, the run
reports an unexpected pass and counts it, so that the list is updated. The
replay of the regressions leaves out the listed pairs.

Exit code: 0 if every run passed, 1 otherwise.
"""

from __future__ import annotations

import argparse
import collections
import io
import json
import os
import random
import re
import shlex
import subprocess
import sys
import tempfile
import threading
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path

import brute
import check
import gen
from wcnf import Instance, parse, read, write_wcnf

SOLVER_DIR = Path(__file__).resolve().parents[1]
DEFAULT_SOLVER = SOLVER_DIR / "build" / "release" / "accusolver"
DEFAULT_CONFIGS = Path(__file__).with_name("fuzz_configs.txt")
DEFAULT_SAVE_DIR = SOLVER_DIR / "tests" / "regressions"


@dataclass
class Failure:
    kind: str  # timeout, exit, unsolved or wrong
    message: str
    config: str


def load_configs(path: Path) -> list[str]:
    configs = []
    for line in path.read_text().splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            configs.append("" if line == "-" else line)
    return configs


def load_known_failures(path: Path) -> list[tuple[str, str, str]]:
    """(instance file, configuration, reason) per line "file | configuration | reason"; # starts a comment."""
    out = []
    if not path.exists():
        return out
    for line in path.read_text().splitlines():
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        parts = [part.strip() for part in line.split("|")]
        if len(parts) < 2 or not parts[0]:
            raise SystemExit(f"{path}: expected 'file | configuration | reason': {line}")
        out.append((parts[0], parts[1], parts[2] if len(parts) > 2 else ""))
    return out


def instance_text(inst: Instance, comments: tuple[str, ...] = ()) -> str:
    out = io.StringIO()
    write_wcnf(inst, out, comments)
    return out.getvalue()


def random_instance(rng: random.Random, max_vars: int, unweighted: bool = False,
                    max2sat: bool = False) -> Instance:
    below = gen.below
    if max2sat:  # soft clauses of one or two literals, no hard clauses
        # Larger and denser than the default draw, so that the search has
        # conflicts and the fork's constraints act (on about 40% of them).
        lo = min(4, max_vars)
        n = lo + below(rng, max_vars - lo + 1)
        m = n + below(rng, 5 * n + 1)
        lengths = [(2,), (1, 2), (1, 2, 2, 2)][below(rng, 3)]
        max_weight = 1 if unweighted else (1, 1, 5, 1000, 10**9)[below(rng, 5)]
        inst = gen.gen_maxsat(rng, n, m, list(lengths), max_weight, 0.0, False)
    else:
        n = 1 + below(rng, max_vars if rng.random() < 0.3 else min(max_vars, 10))
        ratio = (0.5, 1, 2, 4, 6)[below(rng, 5)]
        m = below(rng, int(ratio * n) + 2)
        lengths = [k for k in (1, 2, 2, 3, 4) if rng.random() < 0.6] or [2]
        max_weight = 1 if unweighted else (1, 1, 5, 1000, 10**9)[below(rng, 5)]
        hard = (0.0, 0.0, 0.1, 0.3, 0.7)[below(rng, 5)]
        planted = rng.random() < 0.8
        inst = gen.gen_maxsat(rng, n, m, lengths, max_weight, hard, planted)
    # Dirty clauses for the reader's normalization.
    if inst.soft and rng.random() < 0.15:
        i = below(rng, len(inst.soft))
        w, lits = inst.soft[i]
        if lits:
            inst.soft[i] = (w, lits + (lits[0],))  # a repeated literal
    if inst.soft and rng.random() < 0.1:
        i = below(rng, len(inst.soft))
        w, lits = inst.soft[i]
        if lits:
            inst.soft[i] = (w, lits + (-lits[0],))  # a tautology
    if rng.random() < 0.05:
        inst.soft.append((1 if unweighted else 1 + below(rng, 3), ()))  # an empty soft clause
    if not max2sat and rng.random() < 0.02:
        inst.hard.append(())  # an empty hard clause
    return inst


# The counters of the fork's lookahead mode (C13) that tell whether a run exercised it, by the name in the report.
COVERAGE_KEYS = [("has constraints", "lk_constraints"), ("lookahead ran", "lk_calls"), ("a rule applied", "lk_acts"),
                 ("a literal forced", "lk_forced"), ("a conflict", "lk_conflicts"),
                 ("a contradiction used a constraint", "lk_contras_used"), ("a UB-cut used one", "lk_ub_cuts_used"),
                 ("explanations checked", "lk_check_explanations")]
# C16, step 6: the constraints with a negative bound, put at level 0 as units (lines `c acdc-fixed` and `c acdc-rename`)
UNIT_KEYS = [("units at the start", "units_init"), ("no unit, variable eliminated", "units_gone"),
             ("units at a rebuild", "units_rebuild"),
             ("units found true", "units_true"), ("unit conflicts", "units_conflict"), ("units missed", "units_missed")]


def record_coverage(cover: dict, lock: threading.Lock, config: str, stdout: str) -> None:
    """Count, per configuration, the runs in which the fork's lookahead mode did something: the `c acdc-fixed`
    line has the counters (C13, step 5). A gate that rarely exercises the code proves little."""
    m = re.findall(r"^c acdc-fixed (\{.*\})", stdout, re.M)
    if not m:
        return
    stats = json.loads(m[-1])
    r = re.findall(r"^c acdc-rename (\{.*\})", stdout, re.M)
    if r:
        stats.update({k: v for k, v in json.loads(r[-1]).items() if k.startswith("units_")})
    with lock:
        c = cover.setdefault(config, collections.Counter())
        c["runs"] += 1
        for name, key in COVERAGE_KEYS + UNIT_KEYS:
            if stats.get(key, 0) > 0:
                c[name] += 1
            c[name + " (total)"] += stats.get(key, 0)


def print_coverage(cover: dict) -> None:
    for config, c in cover.items():
        if not c["runs"]:
            continue
        if "-acdc-lookahead" in config:
            parts = [f"{name} {c[name]} ({c[name + ' (total)']})" for name, _ in COVERAGE_KEYS]
            print(f"coverage, '{config}': {c['runs']} runs; instances with the counter above 0 (its total): " + ", ".join(parts))
        parts = [f"{name} {c[name]} ({c[name + ' (total)']})" for name, _ in UNIT_KEYS]
        print(f"units, '{config}': {c['runs']} runs; instances with the counter above 0 (its total): " + ", ".join(parts))


def run_one(solver: list[str], config: str, path: str, inst: Instance, optimum: dict,
            timeout: float, exit_codes: frozenset[int] = frozenset({0}), cover: dict | None = None,
            lock: threading.Lock | None = None) -> Failure | None:
    try:
        proc = subprocess.run(solver + shlex.split(config) + [path],
                              capture_output=True, text=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        return Failure("timeout", f"no answer within {timeout} s", config)
    if proc.returncode not in exit_codes:
        tail = " | ".join(proc.stderr.strip().splitlines()[-3:])
        return Failure("exit", f"exit code {proc.returncode}" + (f": {tail}" if tail else ""), config)
    errors = check.check_output(inst, proc.stdout, optimum)
    status = next((line[2:].strip() for line in proc.stdout.splitlines() if line.startswith("s ")), None)
    if status not in ("OPTIMUM FOUND", "UNSATISFIABLE"):
        return Failure("unsolved", f"s {status}" + "".join(f"; {e}" for e in errors), config)
    if errors:
        return Failure("wrong", "; ".join(errors), config)
    if cover is not None:
        record_coverage(cover, lock, config, proc.stdout)
    return None


def run_text(solver, configs, text, workdir, timeout, max_vars, exit_codes=frozenset({0}), cover=None, lock=None):
    """Runs every configuration on an instance given as WCNF text. The
    instance is parsed back from the text, so the brute force and the checker
    see exactly what the solver reads."""
    inst = parse(text)
    optimum = brute.solve(inst, max_vars)
    fd, path = tempfile.mkstemp(suffix=".wcnf", dir=workdir)
    with os.fdopen(fd, "w") as f:
        f.write(text)
    try:
        return [f for config in configs
                if (f := run_one(solver, config, path, inst, optimum, timeout, exit_codes, cover, lock)) is not None]
    finally:
        os.unlink(path)


def build_text(clauses: list[tuple[int | None, tuple[int, ...]]], renumber: bool) -> str:
    """WCNF text for (weight, literals) pairs; weight None means hard."""
    if renumber:
        used = sorted({abs(l) for _, lits in clauses for l in lits})
        index = {v: i + 1 for i, v in enumerate(used)}
        clauses = [(w, tuple(index[abs(l)] * (1 if l > 0 else -1) for l in lits)) for w, lits in clauses]
    inst = Instance(hard=[lits for w, lits in clauses if w is None],
                    soft=[(w, lits) for w, lits in clauses if w is not None])
    return instance_text(inst)


def shrink(text: str, still_fails, budget: int) -> str:
    """Greedy delta debugging on the clause list, while still_fails(text)."""
    inst = parse(text)
    clauses = [(None, lits) for lits in inst.hard] + [(w, lits) for w, lits in inst.soft]
    calls = 0

    def attempt(candidate):
        nonlocal calls
        if calls >= budget:
            return False
        calls += 1
        return still_fails(build_text(candidate, renumber))

    renumber = True
    if not attempt(clauses):
        renumber = False  # the failure depends on the variable numbering
    progress = True
    while progress and calls < budget:
        progress = False
        chunk = max(1, len(clauses) // 2)
        while chunk >= 1:  # remove chunks of clauses, then single clauses
            i = 0
            while i < len(clauses):
                candidate = clauses[:i] + clauses[i + chunk:]
                if candidate != clauses and attempt(candidate):
                    clauses, progress = candidate, True
                else:
                    i += chunk
            chunk //= 2
        for j in range(len(clauses)):  # remove literals
            k = 0
            while k < len(clauses[j][1]):
                w, lits = clauses[j]
                candidate = clauses[:j] + [(w, lits[:k] + lits[k + 1:])] + clauses[j + 1:]
                if attempt(candidate):
                    clauses, progress = candidate, True
                else:
                    k += 1
        for j in range(len(clauses)):  # make hard clauses soft, weights 1
            w, lits = clauses[j]
            if w is None or w > 1:
                candidate = clauses[:j] + [(1, lits)] + clauses[j + 1:]
                if attempt(candidate):
                    clauses, progress = candidate, True
    return build_text(clauses, renumber)


def save_regression(save_dir: Path, failure: Failure, text: str, origin: str) -> Path:
    save_dir.mkdir(parents=True, exist_ok=True)
    slug = re.sub(r"[^A-Za-z0-9]+", "_", failure.config).strip("_") or "default"
    base = f"{failure.kind}-{slug}-{origin}"
    path = save_dir / f"{base}.wcnf"
    k = 2
    while path.exists():
        path = save_dir / f"{base}-{k}.wcnf"
        k += 1
    config = failure.config or "(default)"
    header = (f"c fuzz.py regression: {failure.kind} under the configuration '{config}'\n"
              f"c {failure.message}\n"
              f"c found as {origin}\n")
    path.write_text(header + text)
    return path


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--solver", default=str(DEFAULT_SOLVER), help="solver command (default: the Release AccuSolver)")
    parser.add_argument("--configs", type=Path, default=DEFAULT_CONFIGS, help="file with one configuration per line")
    parser.add_argument("--config", action="append", help="a configuration; repeatable; overrides --configs")
    parser.add_argument("--count", type=int, default=200, help="random instances to run")
    parser.add_argument("--start", type=int, default=0, help="index of the first random instance")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--max-vars", type=int, default=20)
    parser.add_argument("--timeout", type=float, default=20.0, help="seconds per solver run")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
    parser.add_argument("--save-dir", type=Path, default=DEFAULT_SAVE_DIR)
    parser.add_argument("--no-save", action="store_true", help="do not save failing instances")
    parser.add_argument("--no-shrink", action="store_true")
    parser.add_argument("--max-shrinks", type=int, default=3, help="failures to shrink and save per run")
    parser.add_argument("--shrink-budget", type=int, default=1000, help="solver runs per shrink")
    parser.add_argument("--no-regressions", action="store_true", help="skip the saved regressions")
    parser.add_argument("--known-failures", type=Path, default=None,
                        help="failures that must still fail (default: known_failures.txt in the save directory)")
    parser.add_argument("--unweighted", action="store_true", help="give every soft clause weight 1")
    parser.add_argument("--max2sat", action="store_true",
                        help="draw Max 2-SAT: soft clauses of one or two literals, no hard clauses")
    parser.add_argument("--exit-codes", default="0", help="accepted exit codes, comma-separated (default 0)")
    args = parser.parse_args(argv)

    solver = shlex.split(args.solver)
    configs = args.config if args.config is not None else load_configs(args.configs)
    exit_codes = frozenset(int(code) for code in args.exit_codes.split(","))
    failures = 0
    shrinks = 0
    with tempfile.TemporaryDirectory() as workdir:
        cover: dict = {}
        lock = threading.Lock()

        def run(text, config_list, count=False):
            return run_text(solver, config_list, text, workdir, args.timeout, args.max_vars, exit_codes,
                            cover if count else None, lock)

        regressions = [] if args.no_regressions else sorted(args.save_dir.glob("*.wcnf"))
        known = [] if args.no_regressions else load_known_failures(
            args.known_failures or args.save_dir / "known_failures.txt")
        known_pairs = {(name, tuple(shlex.split(config))) for name, config, _ in known}
        for path in regressions:
            # A pair listed as a known failure is checked below instead of here.
            replay = [c for c in configs if (path.name, tuple(shlex.split(c))) not in known_pairs]
            for failure in run(path.read_text(), replay):
                failures += 1
                config = failure.config or "(default)"
                print(f"FAIL regression {path.name}, configuration '{config}': {failure.kind}: {failure.message}")

        for name, config, reason in known:
            still = run((args.save_dir / name).read_text(), [config])
            if still:
                print(f"known failure {name}, configuration '{config}': still {still[0].kind}, as expected ({reason})")
            else:
                failures += 1
                print(f"UNEXPECTED PASS of the known failure {name}, configuration '{config}': "
                      f"update the list of known failures")

        def job(i):
            rng = random.Random(args.seed * 1000003 + i)
            text = instance_text(random_instance(rng, args.max_vars, args.unweighted, args.max2sat))
            return i, text, run(text, configs, count=True)

        with ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
            results = list(pool.map(job, range(args.start, args.start + args.count)))

        for i, text, run_failures in results:
            for failure in run_failures:
                failures += 1
                config = failure.config or "(default)"
                origin = f"s{args.seed}-i{i}"
                line = f"FAIL instance {i} (seed {args.seed}), configuration '{config}': {failure.kind}: {failure.message}"
                if not args.no_shrink and shrinks < args.max_shrinks:
                    shrinks += 1

                    def still_fails(candidate, failure=failure):
                        return any(f.kind == failure.kind for f in run(candidate, [failure.config]))

                    small = shrink(text, still_fails, args.shrink_budget)
                    inst = parse(small)
                    size = len(inst.hard) + len(inst.soft)
                    line += (f"; shrunk to {size} clause{'s' if size != 1 else ''} and "
                             f"{inst.num_vars} variable{'s' if inst.num_vars != 1 else ''}")
                    # The message for the shrunk instance, which is the one saved.
                    again = [f for f in run(small, [failure.config]) if f.kind == failure.kind]
                    if again:
                        line += f" ({again[0].message})"
                    if not args.no_save:
                        saved = again[0] if again else failure
                        line += f"; saved {save_regression(args.save_dir, saved, small, origin)}"
                print(line)

    print_coverage(cover)
    print(f"fuzz: {len(regressions)} regressions and {args.count} random instances "
          f"(seed {args.seed}) x {len(configs)} configurations: {failures} failures"
          + (f"; {len(known)} known failures checked" if known else ""))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
