#!/usr/bin/env python3
"""C39, C49 (25 Nov): are the one-seed outcomes of the trial's second sample seed noise? The pairs again with seeds 1
and 2, on the 7 instances where one of the two solvers solved and the seed reaches the search.

    python3 -I tools/analysis/c49_seedcheck.py list
    python3 -I tools/analysis/c49_seedcheck.py run [--jobs 3] [--detach]
    python3 -I tools/analysis/c49_seedcheck.py report

The user, 25 Nov, on the second sample's 4 gains and 5 losses on formulas with hard clauses, which the trial did not
foresee: "Then this method is simply not good enough"; on the proposal to run the pairs with two more seeds: "Yes, run
the seed check". Why (notes/results.md, 25 Nov): on 8 of the 10 outcomes MaxACDC differed from MaxCDCL by its number of
conflicts at about MaxCDCL's speed, while a constraint was false at 0 to 7% of MaxCDCL's conflicts on 6 of them; and
MaxCDCL alone differs by more than 10% between two seeds on 54% of the pairs (results/maxcdcl_baseline.csv, 19
instances of 10 s to 10 minutes). If an outcome flips between seeds, it is noise; if a gain holds on every seed, the
constraints help in a way the trial does not see.

The instances: the second sample's 10 pairs that one of the two solvers solved (results/c49_trialtest2.csv), less 3:
  - generalized-hypertree-width: a fault of the encoder (PLAN.md, C49), not an outcome;
  - decision-trees and overcommitted-scheduling: the optimum is 0, so the whole search runs at the upper bound 1, where
    lookahead_ returns before its random choice (Solver.cc: lb == 1; one lookahead call in each of the four runs). The
    seed feeds only that choice (and FurtherLA's, behind it), so it cannot change the search there.
Runs: as c49_trialtest's pairs (the frozen release build; `base` = MaxCDCL's search, `acdc` = the default switches; at
most 300 s of CPU) with -rnd-seed=1 and -rnd-seed=2; the default seed's (91648253) are step 2's. The two runs of an
instance and seed are next to each other in the queue and start together; 6 runs at a time as in step 2 (all 7 are in
the small lane), so that the three seeds run under the same load. Rows in results/c49_seedcheck.csv; outputs in
results/raw/c49_seedcheck/out/ (not committed).

The report: per instance and seed the outcome (c35_trial.judge) and the ratios of time and of conflicts (MaxACDC over
MaxCDCL); over the three seeds the label (gain or loss when every seed gives it, mixed otherwise) and the geometric mean
of the time ratio; each solver's spread over the seeds (its slowest time over its fastest) and MaxCDCL's spread in
conflicts, which the machine's load does not change; in how many of the 9 pairs of runs (any seed against any seed:
adding clauses changes the path, so the seeds of the two solvers are not paired) MaxACDC is faster, where 9 or 0
happens by chance once in 20 (both solvers' three times in one order, 2 of the 20 orders); the peak memory of both.
"""
import argparse
import csv
import math
import subprocess
import sys
import threading
import time
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c35_trial as TR  # noqa: E402
import c49_enccheck as B  # noqa: E402
import c49_runs as R  # noqa: E402

RES = D.RES
STEP2 = RES / "c49_trialtest2.csv"
OUT = RES / "c49_seedcheck.csv"
RAW = RES / "raw" / "c49_seedcheck"
LIMIT = 300
SEEDS = (1, 2)
DEFAULT_SEED = "91648253"
EXCLUDED = {
    "generalized-hypertree-width": "a fault of the encoder (329,214 added clauses; PLAN.md, C49)",
    "decision-trees": "optimum 0: the search runs at the upper bound 1, where the seed is never drawn",
    "overcommitted-scheduling": "optimum 0: the search runs at the upper bound 1, where the seed is never drawn",
}
FIELDS = ["group", "family", "name", "file", "seed", "config", "binary_sha", "limit", "status", "exit_code", "user",
          "real", "rss", "conflicts", "best", "model_error", "guard", "enc", "started", "ended"]


def step2():
    by = defaultdict(dict)
    for r in csv.DictReader(open(STEP2)):
        if r["config"] in ("base", "acdc"):
            by[r["file"]][r["config"]] = r
    return by


def sample():
    out = []
    for f, d in step2().items():
        b, c = d.get("base"), d.get("acdc")
        if b and c and "ok" in (b["status"], c["status"]) and b["family"] not in EXCLUDED:
            out.append(dict(group=b["group"], family=b["family"], name=b["name"], file=f))
    return sorted(out, key=lambda i: i["family"])


def load():
    return list(csv.DictReader(open(OUT))) if OUT.exists() else []


def do_list(a):
    s = sample()
    size = B.text_sizes([dict(file=i["file"]) for i in s])
    by = step2()
    print(f"{len(s)} instances, {len(s) * len(SEEDS) * 2} runs; left out:")
    for k, v in EXCLUDED.items():
        print(f"  {k}: {v}")
    for i in s:
        b, c = by[i["file"]]["base"], by[i["file"]]["acdc"]
        print(f"  {i['family'][:28]:28s} {i['name'][:14]} {R.lane_of(size[i['file']]):6s} {size[i['file']] >> 20:6d} MiB "
              f"default seed: MaxCDCL {b['status']} {b['user']} s, MaxACDC {c['status']} {c['user']} s")
    return 0


def do_run(a):
    if a.detach:  # its own session, with caffeinate tied to it
        RAW.mkdir(parents=True, exist_ok=True)
        log = RAW / "run.log"
        p = subprocess.Popen([sys.executable, "-I", str(Path(__file__).resolve()), "run", "--max-load",
                              str(a.max_load), "--jobs", str(a.jobs)], stdout=open(log, "a"), stderr=subprocess.STDOUT,
                             stdin=subprocess.DEVNULL, start_new_session=True, cwd=str(D.SOLVER))
        subprocess.Popen(["caffeinate", "-i", "-s", "-w", str(p.pid)], stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        (RAW / "run.pid").write_text(str(p.pid))
        print(f"started, pid {p.pid}, log {log}")
        return 0
    binary = R.frozen()["unweighted"]
    s = sample()
    size = B.text_sizes([dict(file=i["file"]) for i in s])
    done = {(r["file"], r["seed"], r["config"]) for r in load()}
    todo = [(i, sd, cfg) for i in s for sd in SEEDS for cfg in ("base", "acdc")
            if (i["file"], str(sd), cfg) not in done]
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    lock = threading.Lock()

    def job(t):
        i, sd, cfg = t
        started = time.strftime("%Y-%m-%d %H:%M:%S")
        outfile = RAW / "out" / f"{i['name']}.{cfg}.s{sd}.txt"
        path, tmp = R.materialize(i["file"], f"seedcheck_{i['name']}_{cfg}_s{sd}")
        try:
            row = R.run_one(binary, path, list(R.CONFIGS[cfg]) + [f"-rnd-seed={sd}"], LIMIT, outfile)
        finally:
            if tmp:
                path.unlink(missing_ok=True)
        row.update(group=i["group"], family=i["family"], name=i["name"], file=i["file"], seed=sd, config=cfg,
                   binary_sha=D.sha(binary), limit=LIMIT, started=started, ended=time.strftime("%Y-%m-%d %H:%M:%S"))
        with lock:
            D.append(OUT, [row], FIELDS)
        print(f"  {i['family'][:24]:24s} seed {sd} {cfg:4s} {row.get('status', ''):10s} user {row.get('user')} "
              f"conflicts {row.get('conflicts')} ({time.strftime('%H:%M:%S')})", flush=True)

    P.wait_for_load(a.max_load)
    print(f"{len(todo)} runs, {binary.name}, {a.jobs} at a time ({time.strftime('%H:%M:%S')})", flush=True)
    for lane, _, par in R.LANES:
        lt = [t for t in todo if R.lane_of(size[t[0]["file"]]) == lane]
        if lt:
            with ThreadPoolExecutor(max_workers=min(par, a.jobs)) as ex:
                list(ex.map(job, lt))
    print(f"ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return do_report(a)


def gmean(xs):
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else None


def do_report(a):
    runs = defaultdict(dict)  # file -> seed -> {config: row}
    for f, d in step2().items():
        runs[f][DEFAULT_SEED] = d
    for r in load():
        runs[r["file"]].setdefault(r["seed"], {})[r["config"]] = r
    order = [DEFAULT_SEED] + [str(s) for s in SEEDS]
    name = {DEFAULT_SEED: "default"}
    print("| family | seed | MaxCDCL s | MaxACDC s | time ratio | conflicts ratio | outcome |")
    print("|---|---|---:|---:|---:|---:|---|")
    summary = []
    for i in sample():
        outs, ratios, spread, mem, bounded = [], [], {"base": [], "acdc": []}, {"base": 0, "acdc": 0}, False
        confl = []
        for sd in order:
            d = runs[i["file"]].get(sd, {})
            b, c = d.get("base"), d.get("acdc")
            if not (b and c):
                continue
            sx, sy = b["status"] == "ok", c["status"] == "ok"
            tx, ty = float(b["user"] or 0), float(c["user"] or 0)
            o = TR.judge(sx, tx, sy, ty)
            outs.append(o)
            ex, ey = (tx if sx else LIMIT), (ty if sy else LIMIT)
            ratio = ey / max(ex, 0.01)
            bounded |= not (sx and sy)
            if sx or sy:
                ratios.append(ratio)
            spread["base"].append(ex)
            spread["acdc"].append(ey)
            mem["base"] = max(mem["base"], int(b["rss"] or 0))
            mem["acdc"] = max(mem["acdc"], int(c["rss"] or 0))
            cx, cy = b["conflicts"], c["conflicts"]
            if sx and cx:
                confl.append(int(cx))
            cr = f"{int(cy) / int(cx):.2f}" if cx and cy and int(cx) else "-"
            mark = "" if sx and sy else (" (bound)")
            print(f"| {i['family'][:28]} | {name.get(sd, sd)} | {f'{tx:.1f}' if sx else 'not'} | "
                  f"{f'{ty:.1f}' if sy else 'not'} | {ratio:.2f}{mark} | {cr} | {o} |")
        c = Counter(outs)
        label = (f"{outs[0]} on every seed" if len(c) == 1 and outs else
                 "mixed: " + ", ".join(f"{k} {v}" for k, v in sorted(c.items())))
        summary.append((i["family"], outs, label, gmean(ratios), bounded,
                        max(spread["base"]) / min(spread["base"]) if spread["base"] else None,
                        max(spread["acdc"]) / min(spread["acdc"]) if spread["acdc"] else None,
                        max(confl) / min(confl) if confl else None,
                        (sum(1 for x in spread["base"] for y in spread["acdc"] if y < x),
                         len(spread["base"]) * len(spread["acdc"])), mem["base"] >> 20, mem["acdc"] >> 20))
    print("\n| family | outcomes (default seed, 1, 2) | over the seeds | geometric mean of the time ratio | "
          "MaxCDCL's spread | MaxACDC's spread | MaxCDCL's spread in conflicts | MaxACDC faster in | "
          "peak memory MiB: MaxCDCL, MaxACDC |")
    print("|---|---|---|---:|---:|---:|---:|---:|---:|")
    for fam, outs, label, gm, bounded, sb, sa, sc, (k, n), mb, ma in summary:
        f = lambda v: f"{v:.2f}" if v is not None else "-"  # noqa: E731
        print(f"| {fam[:28]} | {', '.join(outs)} | {label} | {f(gm)}{' (bound)' if bounded else ''} | {f(sb)} | "
              f"{f(sa)} | {f(sc)} | {k} of {n} | {mb:,}, {ma:,} |")
    print("\n" + ", ".join(f"{k}: {v}" for k, v in sorted(Counter(s[2].split(':')[0] for s in summary).items())))
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("list")
    r = sub.add_parser("run")
    r.add_argument("--max-load", type=float, default=4.0)
    r.add_argument("--detach", action="store_true")
    r.add_argument("--jobs", type=int, default=6)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"list": do_list, "run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
