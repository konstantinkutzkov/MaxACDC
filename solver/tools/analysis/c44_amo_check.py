#!/usr/bin/env python3
"""C44 (22 Nov): the check of the mark fix in WMaxACDC's findAMOs.

    python3 -I tools/analysis/c44_amo_check.py run [--max-load 4]
    python3 -I tools/analysis/c44_amo_check.py report

The user, 22 Nov: "Yes, make the mark fix and run the check". The question: does the fix remove the time before the
first lower bound without changing the search? Three networks of the dense batch (tools/analysis/c43_mpe_overnight.py)
that WMaxACDC solved, with the largest startups: random-net-30-6_network-4 (66 of 153 s before the first lower bound),
-40-5_network-3 (38 of 174 s) and -50-5_network-2 (208 of 680 s). The WMaxACDC built with C44 (4d83a77b704d), with
MaxACDC's default switches, seed 1, 1,200 s, the three at a time; the reference is the same configuration of the
binary built with C43 (d70f77838fde) in results/c43_mpe_dense.csv and results/raw/c43_mpe_dense/out/wmaxacdc/.

report: per network, whether the two outputs agree line for line once the lines that depend on time are left out
(CPU time, rates, memory, the build stamp, the encoder's time), with the first difference if not; the conflicts,
decisions and propagations of both; the time before the first lower bound and the CPU time of both.
Rows go to results/c44_amo_check.csv, outputs to results/raw/c44_amo_check/out/ (not committed).
"""
import argparse
import csv
import re
import shutil
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402

RES = D.RES
LABEL = "c44_amo_check"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
BINARY = (D.SOLVER / "wmaxacdc" / "code" / "simp" / "wmaxacdc", "4d83a77b704d")
DEFAULT = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay", "-acdc-order-degree=-1",
           "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2"]
FOLDER = "data/mse/mpe/maxsat_instances/master_set/weighted/mpe"
INSTANCES = ["random-net-30-6_network-4", "random-net-40-5_network-3", "random-net-50-5_network-2"]
SEED, LIMIT = 1, 1200
REF_CSV = RES / "c43_mpe_dense.csv"
REF_OUT = RES / "raw" / "c43_mpe_dense" / "out" / "wmaxacdc"
FIELDS = D.FIELDS + ["file", "lb_trace", "enc"]
TIMED = re.compile(r"CPU time|/sec|sec\)|Memory|MB|Build Date|Git |time|Time")


def file_of(name):
    return f"{FOLDER}/{name}.net.wcnf"


def out_name(name):
    return f"data_mse_mpe_maxsat_instances_master_set_weighted_mpe_{name}.net.wcnf.s{SEED}.out"


def load(path):
    return {r["instance"]: r for r in csv.DictReader(open(path)) if r["config"] == "wmaxacdc"} if path.exists() else {}


def do_run(a):
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    dst = RAW / "wmaxacdc"
    if not dst.exists():
        shutil.copy2(BINARY[0], dst)
    if D.sha(dst) != BINARY[1]:
        sys.exit(f"{dst} is {D.sha(dst)}, not {BINARY[1]}")
    files = {file_of(s): D.sha(D.REPO / file_of(s)) for s in INSTANCES}
    D.check_label(RAW, dict(binary=BINARY[1], limit=LIMIT, seed=SEED, flags=DEFAULT, files=files))
    done = load(OUT_CSV)
    todo = [s for s in INSTANCES if s not in done]
    print(f"{len(todo)} runs, all at a time", flush=True)
    P.wait_for_load(a.max_load)
    cm = D.commit()

    def task(s):
        row = D.run_one(dst, file_of(s), DEFAULT, SEED, LIMIT, RAW / "out")
        row.update(group=LABEL, family="mpe", instance=s, config="wmaxacdc", seed=SEED, limit=LIMIT,
                   binary_sha=BINARY[1], commit=cm, file=file_of(s))
        return row

    with ThreadPoolExecutor(max_workers=max(1, len(todo))) as ex:
        for row in ex.map(task, todo):
            D.append(OUT_CSV, [row], FIELDS)
            print(f"  {row['instance']:28s} {row['status']:8s} {float(row['user'] or 0):7.1f} s, best {row['best']}, "
                  f"conflicts {row['conflicts']}", flush=True)
    print(f"ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


def kept(path):
    return [ln.rstrip("\n") for ln in open(path, errors="replace") if not TIMED.search(ln)]


def first_lb(r):
    return float(r["lb_trace"].split()[0].split(":")[0]) if r["lb_trace"] else float("nan")


def do_report(a):
    new, ref = load(OUT_CSV), load(REF_CSV)
    print("| network | outputs without time lines | conflicts C43 / C44 | decisions | propagations "
          "| before the first lower bound, s | CPU s |")
    print("|---|---|---|---|---|---|---|")
    for s in INSTANCES:
        if s not in new:
            continue
        x, y = ref[s], new[s]
        lx, ly = kept(REF_OUT / out_name(s)), kept(RAW / "out" / out_name(s))
        same = lx == ly
        note = "identical" if same else "differ"
        if not same:
            k = next((i for i, (p, q) in enumerate(zip(lx, ly)) if p != q), min(len(lx), len(ly)))
            note += f" at kept line {k}: {lx[k] if k < len(lx) else '-'} / {ly[k] if k < len(ly) else '-'}"
        print(f"| {s} | {note} ({len(lx)} lines) | {x['conflicts']} / {y['conflicts']} | {x['decisions']} / "
              f"{y['decisions']} | {x['propagations']} / {y['propagations']} | {first_lb(x):.2f} / {first_lb(y):.2f} "
              f"| {float(x['user']):.0f} / {float(y['user']):.0f} |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    p = sub.add_parser("run")
    p.add_argument("--max-load", type=float, default=4.0)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
