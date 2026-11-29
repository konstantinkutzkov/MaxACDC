#!/usr/bin/env python3
"""Differential check of mixed stay and activation against plain and exhaustive MaxSAT.

The CSV counts instances exercising each path. Each row covers five generators using
the indicated inclusive seed range inside each generator. Every error aborts the run
with the family and seed. The mixed portfolio's flags are used with the optional
fingerprint enabled for equality checks. Each witness is scored on the original input.
"""

import argparse
import csv
import hashlib
import json
from pathlib import Path
import random
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import brute
import check
import portfolio
import wcnf


FAMILIES = ("short", "with-units", "independent-set", "cut", "dense-mixed")
TIMING = {"seconds", "observation_cpu_s", "collection_cpu_s", "fingerprint_cpu_s"}
PATHS = ("clauses", "units", "aux", "remapped", "eliminated", "satisfied", "aux_skipped", "conflict")


def generate(family, seed):
    rng = random.Random(seed)
    n = 10 if seed % 2 else 13
    hard, soft = [], []

    def clause(width):
        return tuple(v if rng.randrange(2) else -v for v in rng.sample(range(1, n + 1), width))

    if family in ("short", "with-units", "dense-mixed"):
        widths = {"short": (2, 2, 2, 3), "with-units": (1, 2, 2, 3), "dense-mixed": (2, 3)}
        dense = family == "dense-mixed"
        for _ in range((6 if dense else 4) * n):
            soft.append((1, clause(rng.choice(widths[family]))))
        hard = [clause(2) for _ in range(2 * n if dense else n // 2)]
    elif family == "independent-set":
        for u in range(1, n + 1):
            soft.append((1, (u,)))
            for v in range(1, u):
                if rng.random() < 0.36:
                    hard.append((-u, -v))
    elif family == "cut":
        hard = [(1, 2, 3)]
        for u in range(1, n + 1):
            for v in range(1, u):
                if rng.random() < 0.45:
                    soft.extend(((1, (u, v)), (1, (-u, -v))))
    else:
        raise ValueError(family)
    return wcnf.Instance(n, hard, soft)


def records(output, name):
    prefix = f"c {name} "
    return [json.loads(line[len(prefix):]) for line in output.splitlines() if line.startswith(prefix)]


def costs(output):
    return [int(value) for value in re.findall(r"^o (\d+)$", output, re.MULTILINE)]


def work(output):
    pattern = r"^c (restarts|conflicts|decisions|propagations)\s*:\s*(\d+)"
    fields = dict(re.findall(pattern, output, re.MULTILINE))
    if len(fields) != 4:
        raise AssertionError("missing solver counters")
    return fields


def solve(binary, path, flags, original, optimum):
    completed = subprocess.run([str(binary.resolve()), *flags, str(path)], text=True,
                               capture_output=True, timeout=10)
    infeasible = optimum["status"] == "UNSATISFIABLE"
    expected_status = "UNSATISFIABLE" if infeasible else "OPTIMUM FOUND"
    output = completed.stdout
    errors = check.check_output(original, output, optimum)
    correct_exit = completed.returncode == (20 if infeasible else 30)
    if not correct_exit or f"s {expected_status}" not in output.splitlines() or errors:
        raise AssertionError(f"{flags}\n{errors}\n{output}\n{completed.stderr}")
    return output


def compare(binary, path, conflicts=0):
    original = wcnf.read(str(path))
    optimum = brute.solve(original)
    outputs = []
    for arm in ("plain", "stay", "activate"):
        _, flags = portfolio.route(True, arm, conflicts)
        if arm != "plain":
            flags.append("-acdc-warm-fingerprint")
        outputs.append(solve(binary, path, flags, original, optimum))
    plain, stay, activate = outputs
    if work(plain) != work(stay) or costs(plain) != costs(stay) or records(stay, "acdc-activation"):
        raise AssertionError("forced stay changed search work, incumbent sequence or attached clauses")
    prefixes = []
    for output in (stay, activate):
        prefixes.append([{k: v for k, v in entry.items() if k not in TIMING}
                         for entry in records(output, "acdc-warm-checkpoint")])
    if prefixes[0] != prefixes[1] or len(prefixes[0]) > 1:
        raise AssertionError(f"pre-action checkpoints differ: {prefixes}")
    activations = records(activate, "acdc-activation")
    if len(activations) != len(prefixes[0]):
        raise AssertionError("the number of activations differs from the number of checkpoints")
    if prefixes[0] and not prefixes[0][0]["fingerprint"]:
        raise AssertionError("missing checkpoint fingerprint")
    if prefixes[0]:
        checkpoint = prefixes[0][0]
        if checkpoint["input_vars"] != original.num_vars:
            raise AssertionError("incorrect original variable count")
        for label, clauses in (("hard", original.hard), ("soft", [c for _, c in original.soft])):
            histogram = [0] * 11
            for clause in clauses:
                histogram[min(10, len(clause))] += 1
            if checkpoint[f"input_{label}_widths"] != histogram:
                raise AssertionError(f"incorrect original {label} clause widths")
    return (prefixes[0][0] if prefixes[0] else {}, activations[0] if activations else {}, optimum)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, action="append", required=True)
    parser.add_argument("--seed-start", type=int, default=0)
    parser.add_argument("--count", type=int, default=30, help="seeds per generator")
    parser.add_argument("--conflicts", type=int, default=0)
    args = parser.parse_args()
    writer = None
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp) / "input.wcnf"
        for binary in args.binary:
            row = dict(binary=binary.name, sha256=hashlib.sha256(binary.read_bytes()).hexdigest(),
                       seed_start=args.seed_start, seed_end=args.seed_start + args.count - 1,
                       min_conflicts=args.conflicts, formulas=0, native_runs=0, hard_unsat=0,
                       checkpoints=0, improved_incumbent=0, with_open_unit=0, with_open_broken=0,
                       with_failed_broken=0, **dict.fromkeys(PATHS, 0))
            for family in FAMILIES:
                for seed in range(args.seed_start, args.seed_start + args.count):
                    with path.open("w") as output:
                        wcnf.write_wcnf(generate(family, seed), output)
                    try:
                        checkpoint, attachment, optimum = compare(binary, path, args.conflicts)
                    except (AssertionError, subprocess.TimeoutExpired) as error:
                        raise SystemExit(f"{binary.name} {family} seed {seed}: {error}") from error
                    row["formulas"] += 1
                    row["native_runs"] += 3
                    row["hard_unsat"] += optimum["status"] == "UNSATISFIABLE"
                    if checkpoint:
                        row["checkpoints"] += 1
                        row["improved_incumbent"] += optimum["cost"] < checkpoint["incumbent"]
                        row["with_open_unit"] += checkpoint["open_unit"] > 0
                        row["with_open_broken"] += checkpoint["open_broken"] > 0
                        row["with_failed_broken"] += checkpoint["broken"] > 0
                        for field in PATHS:
                            row[field] += attachment[field] > 0
            if writer is None:
                writer = csv.DictWriter(sys.stdout, fieldnames=row, lineterminator="\n")
                writer.writeheader()
            writer.writerow(row)


if __name__ == "__main__":
    main()
