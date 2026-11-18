#!/usr/bin/env python3
"""C19: the progress set (solver/PLAN.md, C19): 10 representative instances on which each version of our solver is
measured against MaxCDCL while the solver is being developed (the user, 16 Nov: "Let us select a small representative
set on which to evaluate our improvements. The solver is still not in a shape for longer evaluations").

    python3 tools/analysis/c19_progress.py run --label NAME --binary PATH [--flags "..."] [--seeds 1-10] [--jobs 6]
                                               [--max-load 4]
    python3 tools/analysis/c19_progress.py report --labels NAME [NAME ...]
    python3 tools/analysis/c19_progress.py compare --labels NAME [NAME ...]

--flags adds solver switches after -acdc-encode (C20: --flags "-acdc-budget=1"); compare gives one row per
instance and one column per label: runs solved and instructions against MaxCDCL.

Each instance runs with seeds 1 to 10 (--seeds; the labels run before 17 Nov have seeds 1 to 3, and report and compare
use each label's own seeds) and a limit of 180 s of CPU. MaxCDCL (the fork without switches) runs once per instance
and seed: its solved runs are read from the store (results/maxcdcl_baseline.csv), seed 1 of the others
from results/c19_maxcdcl.csv, and what is missing is run here into results/c19_progress_maxcdcl.csv (every status; a
solved run also goes to the store, source c19_progress). Our runs (-acdc-encode) go to results/c19_progress_<label>.csv,
with the complete stdout of each in results/raw/c19_progress_<label>/ (not committed) and a frozen copy of the binary.
A run starts only once the machine's 1-minute load is under --max-load (other experiments share the machine).

The generated instances are git-ignored; `tools/analysis/c19_dev.py generate` (calibration sizes) writes them again.
"""
import argparse
import json
import math
import os
import shlex
import shutil
import statistics
import sys
import time
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402

RES = D.RES
MAXCDCL_CSV = RES / "c19_progress_maxcdcl.csv"
MAXCDCL_RAW = RES / "raw" / "c19_progress_maxcdcl" / "out"  # complete stdout of each MaxCDCL run (not committed)
SEEDS = list(range(1, 11))  # C20, 17 Nov (the user): 10 seeds; the labels run before have seeds 1 to 3
OLD_SEEDS = [1, 2, 3]  # the seeds of the labels run before manifests (C21) recorded them
LIMIT = 180
MSE = "data/mse/{0}/maxsat_instances/master_set/unweighted/{0}/"
# (family, path, why it is in); chosen 16 Nov from MaxCDCL's 3-minute runs and step 7c's pilot (60 s, seed 1)
PROGRESS = [
    ("maxcut", MSE.format("maxcut") + "random/max_cut_60_420_6.asc.wcnf",
     "counting constraints; step 7c even (MaxCDCL 21 s, 7c 1.00 of its instructions)"),
    ("maxcut", MSE.format("maxcut") + "random/max_cut_60_500_6.asc.wcnf",
     "counting constraints; step 7c loses on the larger graphs (MaxCDCL 38 s, 7c not solved in 60 s)"),
    ("kbtree", MSE.format("kbtree") + "kbtree9_7_3_5_90_6.wcsp.wcnf",
     "counting constraints; step 7c wins (MaxCDCL 26 s, 7c 0.70)"),
    ("biqmac-pm1s", "data/converted/data/biqmac/all/mac/rudy/pm1s_100.9.wcnf", "our Max-Cut class (MaxCDCL 40 s)"),
    ("gen-maxcut-reg4", "data/converted/data/generated/c19/gen-maxcut-reg4-160/gen-maxcut-reg4-160_s1.mc.wcnf",
     "our Max-Cut class, 4-regular (MaxCDCL 51 s)"),
    ("gen-maxcut-sbm", "data/converted/data/generated/c19/gen-maxcut-sbm-140/gen-maxcut-sbm-140_s1.mc.wcnf",
     "our Max-Cut class, two blocks; the hardest MaxCDCL solves (112 s)"),
    ("gen-gnp-d16", "data/generated/c19/gen-gnp-d16-90/gen-gnp-d16-90_s2.wcnf", "our Max 2-SAT class (MaxCDCL 36 s)"),
    ("gen-random_support", "data/generated/c19/gen-random_support-80/gen-random_support-80_s3.wcnf",
     "our Max 2-SAT class (MaxCDCL 64 s)"),
    ("drmx-cryptogen", MSE.format("drmx-cryptogen") + "threshold128_9.wcnf",
     "control without counting constraints; near step 7c's loss there (MaxCDCL 14 s, 7c 1.30; family 1.34)"),
    ("biqmac-pm1s", "data/converted/data/biqmac/all/mac/rudy/pm1s_100.1.wcnf",
     "hard: MaxCDCL does not solve it in 180 s (best 136, lower bound 128)"),
]


def name(path):
    return Path(path).name.replace(".wcnf", "")


def parse_seeds(text):
    """'1-10' or '1,2,3' or '1-3,7' -> the sorted list of seeds."""
    out = set()
    for part in text.split(","):
        lo, _, hi = part.strip().partition("-")
        out.update(range(int(lo), int(hi or lo) + 1))
    if not out or min(out) < 1:
        raise argparse.ArgumentTypeError(f"seeds {text!r}: give positive seeds, e.g. 1-10")
    return sorted(out)


def label_seeds(lab):
    """The seeds a label was run with: those of its manifest, or 1 to 3 for a label run before manifests existed."""
    m = RES / "raw" / f"c19_progress_{lab}" / "manifest.json"
    return json.loads(m.read_text())["seeds"] if m.exists() else list(OLD_SEEDS)


def maxcdcl():
    """(path, seed) -> MaxCDCL's row: the store's solved rows, then results/c19_maxcdcl.csv, then this tool's runs."""
    out = {key: dict(r, best=r["optimum"]) for key, r in D.stored_by_path().items()}
    for path in (D.MAXCDCL_CSV, MAXCDCL_CSV):
        for r in D.read(path):
            out.setdefault((r["instance"], int(r["seed"])), r)
    return out


def wait_for_load(limit):
    if os.getloadavg()[0] < limit:
        return
    print(f"waiting for the 1-minute load to fall under {limit} (now {os.getloadavg()[0]:.1f})", flush=True)
    while os.getloadavg()[0] >= limit:
        time.sleep(30)
    print(f"load {os.getloadavg()[0]:.1f}, starting", flush=True)


def do_run(a):
    out_csv = RES / f"c19_progress_{a.label}.csv"
    raw = RES / "raw" / f"c19_progress_{a.label}"
    (raw / "out").mkdir(parents=True, exist_ok=True)
    MAXCDCL_RAW.mkdir(parents=True, exist_ok=True)
    frozen = raw / "maxacdc"
    bsha = D.sha(a.binary)
    if frozen.exists() and D.sha(frozen) != bsha:
        sys.exit(f"{frozen} holds another binary; a label belongs to one binary")
    if not frozen.exists():
        shutil.copy2(a.binary, frozen)
    mbin = Path(a.maxcdcl_binary)
    msha, cm = D.sha(mbin), D.commit()
    extra = shlex.split(a.flags) if a.flags else []
    seeds = a.seeds
    D.check_label(raw, dict(binary=bsha, flags=extra, seeds=list(seeds), limit=LIMIT,
                            instances=[p for _, p, _ in PROGRESS]), D.read(out_csv), " ".join(["encode"] + extra))
    have = maxcdcl()
    done = {(r["instance"], int(r["seed"])) for r in D.read(out_csv)}
    jobs = [("maxcdcl", f, p, s) for f, p, _ in PROGRESS for s in seeds if (p, s) not in have]
    jobs += [("ours", f, p, s) for f, p, _ in PROGRESS for s in seeds if (p, s) not in done]
    print(f"{sum(j[0] == 'maxcdcl' for j in jobs)} runs of MaxCDCL ({msha}) and {sum(j[0] == 'ours' for j in jobs)} "
          f"of label {a.label} ({bsha}) to make, {LIMIT} s", flush=True)
    wait_for_load(a.max_load)
    t0 = time.time()

    def task(job):
        kind, fam, path, seed = job
        if kind == "maxcdcl":
            row = D.run_one(mbin, path, [], seed, LIMIT, MAXCDCL_RAW)
            row.update(config="plain", binary_sha=msha)
        else:
            row = D.run_one(frozen, path, ["-acdc-encode"] + extra, seed, LIMIT, raw / "out")
            row.update(config=" ".join(["encode"] + extra), binary_sha=bsha)
        row.update(group="progress", family=fam, instance=path, seed=seed, limit=LIMIT, commit=cm)
        return kind, row

    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for k, (kind, row) in enumerate(ex.map(task, jobs), 1):
            if kind == "maxcdcl":
                D.append(MAXCDCL_CSV, [row], D.FIELDS)
                if row["status"] == "ok" and (row["instance"], row["seed"]) not in D.stored_by_path():
                    srow = {f: row.get(f, "") for f in D.mb.FIELDS}
                    srow.update(path=row["instance"], optimum=row["best"], source="c19_progress")
                    D.mb.append([srow])
            else:
                D.append(out_csv, [row], D.FIELDS)
            print(f"  {k}/{len(jobs)} {kind:7s} {name(row['instance'])[:34]:34s} s{row['seed']} {row['status']:8s} "
                  f"{float(row['user'] or 0):6.1f} s, {time.time() - t0:.0f} s in all", flush=True)
    return 0


def ok(r):
    return r is not None and r["status"] == "ok"


def geo(xs):
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")


def fmt_seeds(seeds):
    """[1, ..., 10] -> '1-10'; [1, 3] -> '1,3'."""
    if len(seeds) > 1 and seeds == list(range(seeds[0], seeds[-1] + 1)):
        return f"{seeds[0]}-{seeds[-1]}"
    return ",".join(map(str, seeds))


def pair_ratios(o, q):
    """Instructions and conflicts of our runs `o` against MaxCDCL's runs `q` (the same seeds), where both solve."""
    both = [(x, y) for x, y in zip(o, q) if ok(x) and ok(y)]
    ins = [float(x["instructions"]) / float(y["instructions"]) for x, y in both]
    con = [max(1, int(x["conflicts"])) / max(1, int(y["conflicts"])) for x, y in both]
    return ins, con


def spread(groups):
    """The geometric mean of the ratios in `groups` (one list per instance) and its standard error on the log scale,
    with the instances fixed and the seeds random: sqrt(sum_i n_i s_i^2) / N, where s_i^2 is the variance of the log
    ratios of instance i over its seeds (pooled over the other instances where an instance has a single ratio).
    C20, 17 Nov: how far a version's ratio could move by the seeds alone."""
    logs = [[math.log(x) for x in g] for g in groups if g]
    n = sum(map(len, logs))
    if not n:
        return float("nan"), float("nan")
    var = [statistics.variance(g) if len(g) > 1 else None for g in logs]
    dof = sum(len(g) - 1 for g, v in zip(logs, var) if v is not None)
    pooled = sum((len(g) - 1) * v for g, v in zip(logs, var) if v is not None) / dof if dof else float("nan")
    se = math.sqrt(sum(len(g) * (pooled if v is None else v) for g, v in zip(logs, var))) / n
    return math.exp(sum(map(sum, logs)) / n), se


def show_spread(groups):
    """'0.91 (0.85-0.98)': the geometric mean, and the range of two standard errors around it; '-' without ratios."""
    m, se = spread(groups)
    if math.isnan(m):
        return "-"
    if math.isnan(se):  # a single ratio
        return f"{m:.2f}"
    return f"{m:.2f} ({m * math.exp(-2 * se):.2f}-{m * math.exp(2 * se):.2f})"


def neither(o, q):
    """Where neither solves: the median best cost and lower bound over those seeds, ours / MaxCDCL's, with the lowest
    cost and the highest bound in brackets."""
    nb = [(x, y) for x, y in zip(o, q) if x is not None and y is not None and not ok(x) and not ok(y)]
    if not nb:
        return "-"

    def col(rows, key, f):
        xs = sorted(int(r[key]) for r in rows if r.get(key) not in ("", None))
        return str(f(xs)) if xs else "-"

    med = lambda xs: xs[len(xs) // 2]  # noqa: E731
    xs, ys = [x for x, _ in nb], [y for _, y in nb]
    return (f"{len(nb)} seeds: best {col(xs, 'best', med)} / {col(ys, 'best', med)} ({col(xs, 'best', min)} / "
            f"{col(ys, 'best', min)}); bound {col(xs, 'lb', med)} / {col(ys, 'lb', med)} ({col(xs, 'lb', max)} / "
            f"{col(ys, 'lb', max)})")


def do_report(a):
    have = maxcdcl()
    secs = lambda r: float(r["user"]) if ok(r) else math.inf  # noqa: E731
    med = lambda rs: sorted(secs(r) for r in rs)[len(rs) // 2]  # noqa: E731
    show = lambda x: "> 180" if x == math.inf else f"{x:.0f}"  # noqa: E731
    print(f"The progress set: {len(PROGRESS)} instances, {LIMIT} s of CPU. Seconds: the median over the seeds (> 180: "
          "not solved in most). Instructions, conflicts and the cost per conflict: geometric means of the ratios to "
          "MaxCDCL over the seeds both solve; for instructions, in brackets, two standard errors over the seeds (the "
          "instances fixed). Where neither solves: the median best cost and lower bound over those seeds, ours / "
          "MaxCDCL's, with the lowest cost and the highest bound in brackets.\n")
    for lab in a.labels:
        seeds = label_seeds(lab)
        runs = {(r["instance"], int(r["seed"])): r for r in D.read(RES / f"c19_progress_{lab}.csv")}
        rs = list(runs.values())
        mbin = Counter(have[k].get("binary_sha", "")[:12] for k in ((p, s) for _, p, _ in PROGRESS for s in seeds)
                       if k in have)
        print(f"**{lab}**: seeds {fmt_seeds(seeds)}; binary {sorted({r['binary_sha'] for r in rs})}, commit "
              f"{sorted({r['commit'] for r in rs})}; MaxCDCL's runs by binary {dict(sorted(mbin.items()))}\n")
        print("| # | instance | family | MaxCDCL solved | MaxCDCL s | solved | s | instructions | conflicts | "
              "per conflict | neither solves: best cost; lower bound |")
        print("|---:|---|---|---:|---:|---:|---:|---:|---:|---:|---|")
        alli, allc, allp = [], [], []
        for i, (fam, path, _) in enumerate(PROGRESS, 1):
            q = [have.get((path, s)) for s in seeds]
            o = [runs.get((path, s)) for s in seeds]
            ins, con = pair_ratios(o, q)
            per = [u / v for u, v in zip(ins, con)]
            alli.append(ins)
            allc.append(con)
            allp.append(per)
            mq, mo = [r for r in q if r], [r for r in o if r]
            cells = [str(i), name(path), fam, f"{sum(map(ok, q))} / {len(seeds)}", show(med(mq)) if mq else "-",
                     f"{sum(map(ok, o))} / {len(seeds)}", show(med(mo)) if mo else "-", show_spread([ins])]
            cells += [f"{geo(v):.2f}" if v else "-" for v in (con, per)] + [neither(o, q)]
            print("| " + " | ".join(cells) + " |")
        n_m = sum(ok(have.get((p, s))) for _, p, _ in PROGRESS for s in seeds)
        n_o = sum(ok(runs.get((p, s))) for _, p, _ in PROGRESS for s in seeds)
        print(f"\nSolved: MaxCDCL {n_m}, {lab} {n_o} of {len(PROGRESS) * len(seeds)} runs. Where both solve "
              f"({sum(map(len, alli))} runs): instructions {show_spread(alli)}, conflicts {show_spread(allc)}, per "
              f"conflict {show_spread(allp)} of MaxCDCL's.")
        best = {}
        for rows in (have, runs):
            for (p, _), r in rows.items():
                if r.get("best", "") != "":
                    best[p] = min(best.get(p, math.inf), int(r["best"]))
        wrong = [k for k, r in runs.items() if ok(r) and ok(have.get(k)) and str(r["best"]) != str(have[k]["best"])]
        above = [k for k, r in runs.items() if r.get("lb", "") != "" and int(r["lb"]) > best.get(k[0], math.inf)]
        bad = [r["status"] for r in rs if r["status"] not in ("ok", "timeout")]
        print(f"Optima that differ from MaxCDCL's: {len(wrong)}; lower bounds above a solution's cost: {len(above)}; "
              f"runs with another status: {len(bad)}\n")
    return 0


def do_compare(a):
    have = maxcdcl()
    seeds = {lab: label_seeds(lab) for lab in a.labels}
    union = sorted(set().union(*seeds.values()))
    runs = {lab: {(r["instance"], int(r["seed"])): r for r in D.read(RES / f"c19_progress_{lab}.csv")}
            for lab in a.labels}
    print("Instructions against MaxCDCL: the geometric mean over the seeds both solve, two standard errors over the "
          "seeds in brackets (the instances fixed), then the runs solved of the label's seeds. MaxCDCL's solved runs: "
          f"over seeds {fmt_seeds(union)}.\n")
    print("| instance | MaxCDCL solved | " + " | ".join(f"{lab} (seeds {fmt_seeds(seeds[lab])})" for lab in a.labels)
          + " |")
    print("|---|---:|" + "---:|" * len(a.labels))
    allr = {lab: [] for lab in a.labels}
    for fam, path, _ in PROGRESS:
        cells = []
        for lab in a.labels:
            o = [runs[lab].get((path, s)) for s in seeds[lab]]
            ins, _ = pair_ratios(o, [have.get((path, s)) for s in seeds[lab]])
            allr[lab].append(ins)
            cells.append(f"{show_spread([ins])}, {sum(map(ok, o))}/{len(seeds[lab])}")
        print(f"| {name(path)} | {sum(ok(have.get((path, s))) for s in union)}/{len(union)} | " + " | ".join(cells)
              + " |")
    solved = lambda lab: sum(ok(runs[lab].get((p, s))) for _, p, _ in PROGRESS for s in seeds[lab])  # noqa: E731
    print(f"| all | {sum(ok(have.get((p, s))) for _, p, _ in PROGRESS for s in union)}/{len(PROGRESS) * len(union)} | "
          + " | ".join(f"{show_spread(allr[lab])}, {solved(lab)}/{len(PROGRESS) * len(seeds[lab])}" for lab in a.labels)
          + " |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("run")
    p.add_argument("--label", required=True)
    p.add_argument("--binary", required=True)
    p.add_argument("--flags", default="", help="switches after -acdc-encode, e.g. \"-acdc-budget=1\"")
    p.add_argument("--maxcdcl-binary", default=str(D.g.DEFAULT_BINARY))
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    p.add_argument("--seeds", type=parse_seeds, default=list(SEEDS),
                   help="e.g. 1-10 (the default) or 1-3 for a quick check; a label keeps the seeds it was started with")
    p = sub.add_parser("report")
    p.add_argument("--labels", nargs="+", required=True)
    p = sub.add_parser("compare")
    p.add_argument("--labels", nargs="+", required=True)
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report, "compare": do_compare}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
