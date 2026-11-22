#!/usr/bin/env python3
"""C44 (22 Nov): two-hour runs on the dense mpe networks that WMaxCDCL did not solve in 20 minutes.

    python3 -I tools/analysis/c44_mpe_long.py list
    python3 -I tools/analysis/c44_mpe_long.py run [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c44_mpe_long.py report
    python3 -I tools/analysis/c44_mpe_long.py detail

The user, 22 Nov: "Yes, and give it more than one hour just to make sure we get results, say two hours per run. This
is not a competition, we just want to observe and analyze the results at this stage." The question: within the hour,
and up to two hours, does WMaxACDC solve networks that WMaxCDCL does not? The six networks of C43's dense batch
(tools/analysis/c43_mpe_overnight.py) that WMaxCDCL left unsolved at 20 minutes: random-net-50-5_network-1, -2, -3,
-5, -6 and random-net-40-5_network-7. WMaxACDC solved -2, -6 and 40-5 -7 there, in 680, 1,097 and 1,024 s (C43's
binary; 470 s on -2 with C44's, tools/analysis/c44_amo_check.py).
Binary: the WMaxACDC built with C44 (4d83a77b704d); wmaxcdcl runs it without switches (WMaxCDCL 2026's code path),
wmaxacdc with MaxACDC's default switches. Seeds 1 and 2, 7,200 s, 6 at a time, seed 1 first. WMaxACDC with seed 1 on
-2, -6 and 40-5 -7 is left out: C44 does not change the search, so those runs repeat the dense batch's; report shows
them from results/c44_amo_check.csv (C44's binary) and results/c43_mpe_dense.csv (C43's, whose CPU time includes the
startup that C44 removes: the "first LB" column).
Recorded per run (results/c44_mpe_long.csv; outputs in results/raw/c44_mpe_long/out/<config>/): the outcome, CPU time,
conflicts, decisions, propagations, instructions, peak memory, the times of better solutions (o_trace) and of the lower
bound's steps (lb_trace), and the encoder's summary. Runs already in the file are not repeated, so the same command
resumes a stopped batch.

detail: per run, when the optimum was first found (o_trace) and the time from then to the end; the instructions; and
from the solver's last statistics block ("Formatted Statistics") the lookahead calls per conflict, the lookahead's
propagations per call, the average learned clause length and the share of the lookahead in the solver's ticks; then
the ratios WMaxACDC / WMaxCDCL (geometric means). Also counts the outputs with a "c Added PB" line (printed at the
default verbosity whenever addPBConstraints adds a constraint).
"""
import argparse
import csv
import math
import re
import shutil
import sys
import time
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402

RES = D.RES
LABEL = "c44_mpe_long"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
BINARY = (D.SOLVER / "wmaxacdc" / "code" / "simp" / "wmaxacdc", "4d83a77b704d")
DEFAULT = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay", "-acdc-order-degree=-1",
           "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2"]
CONFIGS = {"wmaxcdcl": [], "wmaxacdc": DEFAULT}
FOLDER = "data/mse/mpe/maxsat_instances/master_set/weighted/mpe"
NETS = ["random-net-50-5_network-1", "random-net-50-5_network-2", "random-net-50-5_network-3",
        "random-net-50-5_network-5", "random-net-50-5_network-6", "random-net-40-5_network-7"]
KNOWN = {"random-net-50-5_network-2", "random-net-50-5_network-6", "random-net-40-5_network-7"}  # wmaxacdc, seed 1
SEEDS, LIMIT, HOUR = [1, 2], 7200, 3600
JOBS = [(cfg, s, seed) for seed in SEEDS for s in NETS for cfg in CONFIGS
        if not (cfg == "wmaxacdc" and seed == 1 and s in KNOWN)]
FIELDS = D.FIELDS + ["file", "lb_trace", "enc"]


def file_of(name):
    return f"{FOLDER}/{name}.net.wcnf"


def load(path, configs=None):
    runs = {}
    if path.exists():
        for r in csv.DictReader(open(path)):
            if configs is None or r["config"] in configs:
                runs[(r["config"], r["instance"], int(r["seed"]))] = r
    return runs


def todo(runs):
    return [j for j in JOBS if j not in runs]


def do_list(a):
    print(f"{len(JOBS)} runs ({len(NETS)} networks, seeds {SEEDS}, {LIMIT} s); {len(todo(load(OUT_CSV)))} to do")
    for j in todo(load(OUT_CSV)):
        print("  ", *j)
    return 0


def do_run(a):
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    dst = RAW / "wmaxacdc"
    if not dst.exists():
        shutil.copy2(BINARY[0], dst)
    if D.sha(dst) != BINARY[1]:
        sys.exit(f"{dst} is {D.sha(dst)}, not {BINARY[1]}")
    files = {file_of(s): D.sha(D.REPO / file_of(s)) for s in NETS}
    D.check_label(RAW, dict(binary=BINARY[1], limit=LIMIT, seeds=SEEDS, configs=CONFIGS, files=files,
                            jobs=[list(j) for j in JOBS]))
    jobs = todo(load(OUT_CSV))
    print(f"{len(jobs)} runs, up to {a.jobs} at a time ({time.strftime('%Y-%m-%d %H:%M:%S')})", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()

    def task(j):
        cfg, s, seed = j
        sub = RAW / "out" / cfg
        sub.mkdir(parents=True, exist_ok=True)
        row = D.run_one(dst, file_of(s), CONFIGS[cfg], seed, LIMIT, sub)
        row.update(group=LABEL, family="mpe", instance=s, config=cfg, seed=seed, limit=LIMIT,
                   binary_sha=BINARY[1], commit=cm, file=file_of(s))
        return row

    k = 0
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        running, queue = {}, list(jobs)
        while queue or running:
            while queue and len(running) < a.jobs:
                j = queue.pop(0)
                running[ex.submit(task, j)] = j
            done, _ = wait(running, return_when=FIRST_COMPLETED)
            for fut in done:
                running.pop(fut)
                row = fut.result()
                k += 1
                D.append(OUT_CSV, [row], FIELDS)
                print(f"  {k}/{len(jobs)} {row['config']:8s} {row['instance']:28s} seed {row['seed']} {row['status']:8s} "
                      f"{float(row['user'] or 0):7.1f} s, best {row['best'] or '-'}, lb {row['lb'] or '-'}, "
                      f"conflicts {row['conflicts']}, {time.time() - t0:.0f} s in all ({time.strftime('%H:%M:%S')})",
                      flush=True)
    print(f"ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


def gmean(xs):
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")


def first_lb(r):
    return float(r["lb_trace"].split()[0].split(":")[0]) if r.get("lb_trace") else float("nan")


def do_report(a):
    runs = load(OUT_CSV)
    known = {}
    for path, tag in ((RES / "c44_amo_check.csv", "C44 check"), (RES / "c43_mpe_dense.csv", "C43 dense batch")):
        for key, r in load(path, {"wmaxacdc"}).items():
            if key[1] in KNOWN and key[2] == 1 and key not in known:
                known[key] = dict(r, source=tag)
    cell = lambda r: (f"{r['status']}, {float(r['user']):.0f} s, best {r['best'] or '-'}, lb {r['lb'] or '-'}"  # noqa: E731
                      + (f" ({r['source']}; first LB {first_lb(r):.0f} s)" if r.get("source") else ""))
    print("| network | seed | WMaxCDCL | WMaxACDC | CPU ratio |")
    print("|---|---:|---|---|---:|")
    solved = {c: {h: 0 for h in (HOUR, LIMIT)} for c in CONFIGS}
    ratios = []
    for seed in SEEDS:
        for s in NETS:
            x = runs.get(("wmaxcdcl", s, seed))
            y = runs.get(("wmaxacdc", s, seed)) or known.get(("wmaxacdc", s, seed))
            if not (x and y):
                continue
            for c, r in (("wmaxcdcl", x), ("wmaxacdc", y)):
                for h in (HOUR, LIMIT):
                    if r["status"] == "ok" and float(r["user"]) <= h:
                        solved[c][h] += 1
            q = ""
            if x["status"] == "ok" and y["status"] == "ok":
                ratios.append(float(y["user"]) / float(x["user"]))
                q = f"{ratios[-1]:.2f}" + (" OPTIMA DIFFER" if x["best"] != y["best"] else "")
            print(f"| {s} | {seed} | {cell(x)} | {cell(y)} | {q} |")
    print(f"\nsolved within the hour: WMaxCDCL {solved['wmaxcdcl'][HOUR]}, WMaxACDC {solved['wmaxacdc'][HOUR]}; "
          f"within two hours: WMaxCDCL {solved['wmaxcdcl'][LIMIT]}, WMaxACDC {solved['wmaxacdc'][LIMIT]}; "
          f"both solve: {len(ratios)}, CPU ratio {gmean(ratios):.2f}")
    return 0


KNOWN_OUT = {"C44 check": RES / "raw" / "c44_amo_check" / "out",
             "C43 dense batch": RES / "raw" / "c43_mpe_dense" / "out" / "wmaxacdc"}


def out_path(r):
    name = f"{r['file'].replace('/', '_')}.s{r['seed']}.out"
    return (KNOWN_OUT[r["source"]] if r.get("source") else RAW / "out" / r["config"]) / name


def solver_stats(path):
    txt = open(path, errors="replace").read()
    d = {k: float(v) for k, v in (kv.split("=") for kv in re.findall(r"Formatted Statistics: (.*)", txt)[-1].split())}
    d["added_pb"] = "c Added PB" in txt
    return d


def first_opt(r):
    trace = [(float(t), int(c)) for t, c in (x.split(":") for x in r["o_trace"].split())]
    return min(t for t, c in trace if c == int(r["best"]))


def do_detail(a):
    runs = load(OUT_CSV)
    for path, tag in ((RES / "c44_amo_check.csv", "C44 check"), (RES / "c43_mpe_dense.csv", "C43 dense batch")):
        for key, r in load(path, {"wmaxacdc"}).items():
            if key[1] in KNOWN and key[2] == 1 and key not in runs:
                runs[key] = dict(r, source=tag)
    print("| network | seed | solver | CPU s | optimum first found, s | then to the end, s | conflicts | lookahead calls "
          "per conflict | lookahead propagations per call | learned clause length | lookahead share of ticks |")
    print("|---|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|")
    q = {k: [] for k in ("cpu", "instructions", "find", "conflicts", "la_per_conf", "prop_per_la", "clause_len")}
    later, pb, outs = 0, 0, 0
    for seed in SEEDS:
        for s in NETS:
            x, y = runs[("wmaxcdcl", s, seed)], runs[("wmaxacdc", s, seed)]
            m = {}
            for c, r in (("WMaxCDCL", x), ("WMaxACDC", y)):
                d = solver_stats(out_path(r))
                outs, pb = outs + 1, pb + d["added_pb"]
                f, u = first_opt(r), float(r["user"])
                m[c] = dict(cpu=u, instructions=float(r["instructions"]), find=f, after=u - f, conflicts=d["conflicts"],
                            la_per_conf=d["LA_num"] / d["conflicts"], prop_per_la=d["LA_prop"] / d["LA_num"],
                            clause_len=d["avg_conf_len"])
                print(f"| {s} | {seed} | {c} | {u:.0f} | {f:.0f} | {u - f:.0f} | {d['conflicts']:.0f} | "
                      f"{m[c]['la_per_conf']:.2f} | {m[c]['prop_per_la']:.0f} | {d['avg_conf_len']:.0f} | "
                      f"{d['lk_ticks(%)']:.0f}% |")
            for k in q:
                q[k].append(m["WMaxACDC"][k] / m["WMaxCDCL"][k])
            later += m["WMaxACDC"]["after"] < m["WMaxCDCL"]["after"]
    print("\nWMaxACDC / WMaxCDCL, geometric mean (min to max) over the 12 pairs:")
    for k, v in q.items():
        print(f"  {k:13s} {gmean(v):.2f} ({min(v):.2f} to {max(v):.2f})")
    print(f"WMaxACDC finds the optimum first in {sum(v < 1 for v in q['find'])} of 12 pairs; its time from the optimum "
          f"to the end is the shorter in {later} of 12")
    print(f"outputs with a 'c Added PB' line: {pb} of {outs}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("list")
    p = sub.add_parser("run")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    sub.add_parser("report")
    sub.add_parser("detail")
    a = ap.parse_args(argv[1:])
    return {"list": do_list, "run": do_run, "report": do_report, "detail": do_detail}.get(
        a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
