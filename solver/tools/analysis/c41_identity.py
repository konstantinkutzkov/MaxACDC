#!/usr/bin/env python3
"""C41, step 1 (21 Nov): the identity check of the fork. With the ACDC encoder and low-degree input pass disabled,
WMaxACDC must search as WMaxCDCL 2026 does: the same o, s and v lines, conflicts, decisions and propagations, seed 1.

    python3 -I tools/analysis/c41_identity.py ising [--jobs 6] [--binary B]
    python3 -I tools/analysis/c41_identity.py random [--count 200] [--seed 1] [--jobs 6] [--binary B]

ising: the 12 Ising instances that WMaxCDCL alone solved within 90 s in C07's screen (the files without the
constraints), against the screen's recorded runs of the frozen binary 16ed8138176d (results/c07_screen.csv and
its raw outputs). Only the fork runs.
random: weighted formulas of tools/fuzz.py's two draws (weighted partial Max-SAT with hard clauses, and weighted
Max 2-SAT), `count` of each, run with both binaries.

--binary: another build of the fork (default wmaxacdc/code/simp/wmaxacdc). Exit status 0 when every run is
identical.
"""
import argparse
import csv
import random
import re
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))
import c19_dev as D  # noqa: E402
from solver_input import original_input_flags  # noqa: E402
import fuzz  # noqa: E402

FROZEN = D.RES / "raw" / "c07_screen" / "wmaxcdcl"
FROZEN_SHA = "16ed8138176d"
FORK = D.SOLVER / "wmaxacdc" / "code" / "simp" / "wmaxacdc"
SCREEN_CSV = D.RES / "c07_screen.csv"
SCREEN_OUT = D.RES / "raw" / "c07_screen" / "out" / "wmaxcdcl"
ISING = ["t2g10_5555", "t2g10_6666", "t2g10_7777", "t2g15_5555", "t2g15_6666", "t2g15_7777",
         "t3g5_5555", "t3g5_6666", "t3g5_7777", "t2g20_5555", "t2g20_6666", "t2g20_7777"]
COUNTS = ("conflicts", "decisions", "propagations")


def lines_of(stdout):
    """What must be equal in the output: the o lines in order, the s line and the v line."""
    o = re.findall(r"^o .*$", stdout, re.M)
    s = re.findall(r"^s .*$", stdout, re.M)
    v = re.findall(r"^v .*$", stdout, re.M)
    return {"o": o, "s": s, "v": v}


def differences(a_row, a_out, b_row, b_out):
    diff = [k for k in COUNTS if str(a_row.get(k)) != str(b_row.get(k))]
    la, lb = lines_of(a_out), lines_of(b_out)
    diff += [f"{k} lines" for k in ("o", "s", "v") if la[k] != lb[k]]
    return diff


def run(binary, path, raw_dir, limit):
    raw_dir.mkdir(parents=True, exist_ok=True)
    row = D.run_one(binary, path, original_input_flags(binary), 1, limit, raw_dir)
    out = (raw_dir / D.raw_name(path, 1)).read_text()
    return row, out


def do_ising(a):
    screen = {r["instance"]: r for r in csv.DictReader(open(SCREEN_CSV)) if r["config"] == "wmaxcdcl"}
    paths = {s: f"data/converted/c07/ising/{s}.wcnf" for s in ISING}
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(max_workers=a.jobs) as ex:
        runs = dict(zip(ISING, ex.map(lambda s: run(a.binary, paths[s], Path(tmp), 300), ISING)))
    bad = 0
    for s in ISING:
        row, out = runs[s]
        ref = screen[s]
        ref_out = (SCREEN_OUT / D.raw_name(paths[s], 1)).read_text()
        diff = differences(ref, ref_out, row, out)
        bad += bool(diff)
        print(f"  {s:12s} {row['status']:8s} conflicts {row['conflicts']:>7} (screen {ref['conflicts']:>7})  "
              f"{'identical' if not diff else 'DIFFERS: ' + ', '.join(diff)}")
    print(f"{len(ISING) - bad} of {len(ISING)} identical")
    return 1 if bad else 0


def do_random(a):
    if D.sha(FROZEN) != FROZEN_SHA:
        sys.exit(f"{FROZEN} is not the frozen binary {FROZEN_SHA}")
    rng = random.Random(a.seed)
    insts = [(f"{kind}-{i}", fuzz.random_instance(rng, 20, max2sat=(kind == "max2sat")))
             for kind in ("default", "max2sat") for i in range(a.count)]
    bad, kinds = 0, {}
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        for name, inst in insts:
            (tmp / f"{name}.wcnf").write_text(fuzz.instance_text(inst))

        def both(item):
            name = item[0]
            path = str(tmp / f"{name}.wcnf")
            return run(FROZEN, path, tmp / "frozen", 20), run(a.binary, path, tmp / "fork", 20)
        with ThreadPoolExecutor(max_workers=a.jobs) as ex:
            results = list(ex.map(both, insts))
    for (name, _), ((ra, oa), (rb, ob)) in zip(insts, results):
        diff = differences(ra, oa, rb, ob)
        kind = name.split("-")[0]
        k = kinds.setdefault(kind, [0, 0, set()])
        k[0] += 1
        k[1] += bool(diff)
        k[2].add(ra["status"])
        if diff:
            bad += 1
            print(f"  {name}: DIFFERS: {', '.join(diff)}")
    for kind, (n, nb, statuses) in kinds.items():
        print(f"{kind}: {n - nb} of {n} identical (statuses of the frozen binary: {', '.join(sorted(statuses))})")
    return 1 if bad else 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("mode", choices=["ising", "random"])
    ap.add_argument("--count", type=int, default=200)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--jobs", type=int, default=6)
    ap.add_argument("--binary", type=Path, default=FORK)
    a = ap.parse_args(argv[1:])
    return do_ising(a) if a.mode == "ising" else do_random(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
