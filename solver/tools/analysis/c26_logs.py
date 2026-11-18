#!/usr/bin/env python3
"""C26, step 1 (18 Nov): where each run spends its conflicts, from the logs we have; no solver runs
(solver/PLAN.md, C26).

    python3 -I tools/analysis/c26_logs.py [--csv OUT]

(a) The hypothesis of C26 (the user, 18 Nov: "we need to explain first if the optimum bound would really help in
combination with constraints"): the constraints remove solutions as well as branches, so they could make a given cost
harder to reach and lower costs easier to rule out. MaxCDCL's log has a line at each change of its bound: `c UB=<k>
succs, confls=<n>` when a solution of cost below k is found at conflict n, and `c UB=<k> fails, cnfls=<n>` when
nothing costs less than k (the opening's caps, and the end). A solved run splits into three parts, by conflicts:
    caps   the opening's failed caps, before the first solution: no cost below the cap;
    reach  from there to the solution of the final cost;
    below  after it, until the run has ruled out every lower cost.
For every instance and seed that both MaxCDCL and MaxACDC solve, the parts are compared; the hypothesis predicts
MaxACDC's reach above MaxCDCL's and its below under MaxCDCL's. Ratios are of geometric means over the seeds both solve,
with one conflict added to each part (a part can be 0). The two solvers' searches differ from the start, so the seeds
pair runs only to keep the samples equal.

(b) Phase 1 for free: from the runners' CSV files, how soon MaxCDCL's own search reaches its final cost on the instances
it solves: the time of its last better solution (o_trace, wall-clock seconds; with at most 6 runs on the 14 cores
about the CPU time) as a share of its run, and, for a phase 1 of T seconds, the share of the runs longer than T that
hold their final cost at T.

(c) A control: Max-Cut on a 3-regular graph, where a single move never ties (odd degree), so the constraints remove no
optimal cut: every constraint (C18 step 7c, the encoder of 15 Nov; on such a graph today's settings keep all of them)
against MaxCDCL on maxcut-reg3_s5, seeds 1 to 10 (MaxCDCL read the edge list there, C10; the same graph).

The sources (results/raw, not committed): MaxACDC with the current settings on the progress set (c19_progress_c20_base);
MaxCDCL's seeds 2 to 10 there (c19_progress_maxcdcl) and its seed 1 (c19_maxcdcl, else the conflict trail's run, which
has the same search); the hour runs (c20_frontier); reg4-190_s3's seeds 2 and 3 (c20_single_reg4-190-s3-seeds);
pm1s_100.1, seed 1 (c20_single_pm1s1).
"""
import argparse
import csv
import math
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402

RES = D.RES
RAW = RES / "raw"
EVENT = re.compile(r"^c UB=(\d+) (succs|fails), c(?:o)?nfls=(\d+)", re.M)
TOTAL = re.compile(r"^c conflicts\s*:\s*(\d+)", re.M)
REG3 = "..__data__generated__maxcut-reg3__maxcut-reg3_s5.mc.maxacdc-seed{}.out"


def split(text):
    """(caps, reach, below) conflicts of a solved run; None if the run did not solve or found no solution."""
    if "s OPTIMUM FOUND" not in text:
        return None
    total = TOTAL.findall(text)
    ev = [(kind, int(n)) for _, kind, n in EVENT.findall(text)]
    succ = [i for i, (kind, _) in enumerate(ev) if kind == "succs"]
    if not total or not succ:
        return None
    caps = max([n for kind, n in ev[:succ[0]] if kind == "fails"], default=0)
    last = ev[succ[-1]][1]
    return caps, last - caps, int(total[-1]) - last


def read(path):
    return split(Path(path).read_text(errors="replace")) if path and Path(path).exists() else None


def short(path):
    return Path(path).name.replace(".wcnf", "")


def pairs():
    """(group, instance, seed, MaxCDCL's log, MaxACDC's log) of every run pair on disk."""
    out = []
    for _, path, _ in P.PROGRESS:
        for s in range(1, 11):
            if s == 1:
                cands = [RAW / "c19_maxcdcl" / "out" / D.raw_name(path, 1), RAW / "c20_trail" / f"{short(path)}.s1.out"]
                cdcl = next((c for c in cands if c.exists()), None)
            else:
                cdcl = RAW / "c19_progress_maxcdcl" / "out" / D.raw_name(path, s)
            out.append(("3 minutes", short(path), s, cdcl, RAW / "c19_progress_c20_base" / "out" / D.raw_name(path, s)))
    for r in D.read(RES / "c20_frontier.csv"):
        if r["config"] == "maxcdcl":
            p = r["instance"]
            out.append(("an hour", short(p), 1, RAW / "c20_frontier" / "out" / "maxcdcl" / D.raw_name(p, 1),
                        RAW / "c20_frontier" / "out" / "rule" / D.raw_name(p, 1)))
    p = "data/converted/data/generated/c19/gen-maxcut-reg4-190/gen-maxcut-reg4-190_s3.mc.wcnf"
    for s in (2, 3):
        d = RAW / "c20_single_reg4-190-s3-seeds" / "out"
        out.append(("an hour", short(p), s, d / "maxcdcl" / D.raw_name(p, s), d / "rule" / D.raw_name(p, s)))
    p = "data/converted/data/biqmac/all/mac/rudy/pm1s_100.1.wcnf"
    d = RAW / "c20_single_pm1s1" / "out"
    out.append(("an hour", short(p), 1, d / "maxcdcl" / D.raw_name(p, 1), d / "rule" / D.raw_name(p, 1)))
    for s in range(1, 11):
        out.append(("control", "maxcut-reg3_s5", s, RAW / "c10_seeds" / "gen-maxcut-reg3" / REG3.format(s),
                    RAW / "c18_step7c" / "out" / f"maxcut-reg3_s5.s{s}.out"))
    return out


def gm(xs):
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")


def summary(rows):
    """Per (group, instance): geometric means of each part over the seeds both solve, and the counts."""
    by = {}
    for r in rows:
        by.setdefault((r["group"], r["instance"]), []).append(r)
    out = []
    for (g, inst), rs in by.items():
        both = [r for r in rs if r["cdcl"] and r["acdc"]]
        if not both:
            out.append(dict(group=g, instance=inst, seeds=0, missing=sum(r["cdcl_log"] is None for r in rs)))
            continue
        m = {f"{who}_{part}": gm([r[who][i] + 1 for r in both]) for who in ("cdcl", "acdc")
             for i, part in enumerate(("caps", "reach", "below"))}
        out.append(dict(group=g, instance=inst, seeds=len(both), **m,
                        reach=m["acdc_reach"] / m["cdcl_reach"], below=m["acdc_below"] / m["cdcl_below"],
                        up_down=sum(r["acdc"][1] > r["cdcl"][1] and r["acdc"][2] < r["cdcl"][2] for r in both)))
    return out


def phase1(ts=(10, 30, 60, 120, 300)):
    """MaxCDCL's solved runs: (time of the last better solution, CPU time) from the runners' CSV files."""
    runs = []
    srcs = [(RES / "c19_maxcdcl.csv", "plain"), (RES / "c19_progress_maxcdcl.csv", "plain"),
            (RES / "c20_frontier.csv", "maxcdcl"), (RES / "c20_single_reg4-190-s3-seeds.csv", "maxcdcl"),
            (RES / "c20_single_pm1s1.csv", "maxcdcl")]
    seen = set()
    for f, cfg in srcs:
        for r in D.read(f):
            if r.get("config") != cfg or r["status"] != "ok" or not r.get("o_trace"):
                continue
            key = (r["instance"], int(r["seed"]))
            if key in seen:
                continue
            seen.add(key)
            last = float(r["o_trace"].split()[-1].split(":")[0])
            runs.append((r["instance"], int(r["seed"]), last, float(r["user"])))
    table = []
    for t in ts:
        longer = [r for r in runs if r[3] > t]
        table.append((t, len(longer), sum(r[2] <= t for r in longer)))
    return runs, table


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--csv", help="one row per run pair")
    a = ap.parse_args(argv[1:])
    rows = []
    for g, inst, s, cl, al in pairs():
        rows.append(dict(group=g, instance=inst, seed=s, cdcl_log=cl if cl and Path(cl).exists() else None,
                         cdcl=read(cl), acdc=read(al)))
    print("(a) Conflicts per part, geometric means over the seeds both solve (+1 each); reach and below: MaxACDC / "
          "MaxCDCL; 'reach up, below down': the seeds where MaxACDC's reach is larger and its below smaller.\n")
    print("| group | instance | seeds both solve | MaxCDCL caps / reach / below | MaxACDC caps / reach / below | "
          "reach | below | reach up, below down |")
    print("|---|---|---:|---:|---:|---:|---:|---:|")
    summ = summary(rows)
    for s in summ:
        if not s["seeds"]:
            print(f"| {s['group']} | {s['instance']} | 0 | | | | | |")
            continue
        print(f"| {s['group']} | {s['instance']} | {s['seeds']} | {s['cdcl_caps']:,.0f} / {s['cdcl_reach']:,.0f} / "
              f"{s['cdcl_below']:,.0f} | {s['acdc_caps']:,.0f} / {s['acdc_reach']:,.0f} / {s['acdc_below']:,.0f} | "
              f"{s['reach']:.2f} | {s['below']:.2f} | {s['up_down']} of {s['seeds']} |")
    for g in ("3 minutes", "an hour", "control"):
        rs = [r for r in rows if r["group"] == g and r["cdcl"] and r["acdc"]]
        if rs:
            rr = gm([(r["acdc"][1] + 1) / (r["cdcl"][1] + 1) for r in rs])
            br = gm([(r["acdc"][2] + 1) / (r["cdcl"][2] + 1) for r in rs])
            ud = sum(r["acdc"][1] > r["cdcl"][1] and r["acdc"][2] < r["cdcl"][2] for r in rs)
            du = sum(r["acdc"][1] < r["cdcl"][1] and r["acdc"][2] > r["cdcl"][2] for r in rs)
            print(f"\n{g}: {len(rs)} pairs; reach {rr:.2f}, below {br:.2f} (geometric means of the pairs' ratios); "
                  f"reach up and below down in {ud}, the opposite in {du}")
    miss = [(r["group"], r["instance"], r["seed"]) for r in rows if r["cdcl_log"] is None]
    if miss:
        print(f"\nno MaxCDCL log for {len(miss)} pairs: {miss[:6]}{' ...' if len(miss) > 6 else ''}")
    runs, table = phase1()
    shares = sorted(r[2] / r[3] for r in runs if r[3] >= 1)
    print(f"\n(b) MaxCDCL's {len(runs)} solved runs with a time course: the last better solution comes at a median "
          f"{shares[len(shares) // 2]:.0%} of the run (runs of at least 1 s; quartiles {shares[len(shares) // 4]:.0%} "
          f"and {shares[3 * len(shares) // 4]:.0%}).")
    print("\n| phase 1 of T seconds | runs longer than T | holding their final cost at T |")
    print("|---:|---:|---:|")
    for t, n, k in table:
        print(f"| {t} | {n} | {k} ({k / n:.0%}) |" if n else f"| {t} | 0 | |")
    if a.csv:
        with open(a.csv, "w", newline="") as fh:
            w = csv.writer(fh)
            w.writerow(["group", "instance", "seed", "cdcl_caps", "cdcl_reach", "cdcl_below", "acdc_caps", "acdc_reach",
                        "acdc_below"])
            for r in rows:
                if r["cdcl"] and r["acdc"]:
                    w.writerow([r["group"], r["instance"], r["seed"], *r["cdcl"], *r["acdc"]])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
