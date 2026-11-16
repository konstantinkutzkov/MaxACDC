#!/usr/bin/env python3
"""C19: the progress set (solver/PLAN.md, C19): 10 representative instances on which each version of our solver is
measured against MaxCDCL while the solver is being developed (the user, 16 Nov: "Let us select a small representative
set on which to evaluate our improvements. The solver is still not in a shape for longer evaluations").

    python3 tools/analysis/c19_progress.py run --label NAME --binary PATH [--flags "..."] [--jobs 6] [--max-load 4]
    python3 tools/analysis/c19_progress.py report --labels NAME [NAME ...]
    python3 tools/analysis/c19_progress.py compare --labels NAME [NAME ...]

--flags adds solver switches after -acdc-encode (C20: --flags "-acdc-budget=1"); compare gives one row per
instance and one column per label: runs solved and instructions against MaxCDCL.

Each instance runs with seeds 1, 2 and 3 and a limit of 180 s of CPU. MaxCDCL (the fork without switches) runs once
per instance and seed: its solved runs are read from the store (results/maxcdcl_baseline.csv), seed 1 of the others
from results/c19_maxcdcl.csv, and what is missing is run here into results/c19_progress_maxcdcl.csv (every status; a
solved run also goes to the store, source c19_progress). Our runs (-acdc-encode) go to results/c19_progress_<label>.csv,
with the complete stdout of each in results/raw/c19_progress_<label>/ (not committed) and a frozen copy of the binary.
A run starts only once the machine's 1-minute load is under --max-load (other experiments share the machine).

The generated instances are git-ignored; `tools/analysis/c19_dev.py generate` (calibration sizes) writes them again.
"""
import argparse
import math
import os
import shlex
import shutil
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402

RES = D.RES
MAXCDCL_CSV = RES / "c19_progress_maxcdcl.csv"
MAXCDCL_RAW = RES / "raw" / "c19_progress_maxcdcl" / "out"  # complete stdout of each MaxCDCL run (not committed)
SEEDS = [1, 2, 3]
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
    D.check_label(raw, dict(binary=bsha, flags=extra, seeds=list(SEEDS), limit=LIMIT,
                            instances=[p for _, p, _ in PROGRESS]), D.read(out_csv), " ".join(["encode"] + extra))
    have = maxcdcl()
    done = {(r["instance"], int(r["seed"])) for r in D.read(out_csv)}
    jobs = [("maxcdcl", f, p, s) for f, p, _ in PROGRESS for s in SEEDS if (p, s) not in have]
    jobs += [("ours", f, p, s) for f, p, _ in PROGRESS for s in SEEDS if (p, s) not in done]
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


def do_report(a):
    have = maxcdcl()
    runs = {lab: {(r["instance"], int(r["seed"])): r for r in D.read(RES / f"c19_progress_{lab}.csv")}
            for lab in a.labels}
    ok = lambda r: r is not None and r["status"] == "ok"  # noqa: E731
    secs = lambda r: float(r["user"]) if ok(r) else math.inf  # noqa: E731
    geo = lambda xs: math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")  # noqa: E731
    med = lambda rs: sorted(secs(r) for r in rs)[len(rs) // 2]  # noqa: E731
    show = lambda x: "> 180" if x == math.inf else f"{x:.0f}"  # noqa: E731
    print(f"The progress set: {len(PROGRESS)} instances, seeds {SEEDS[0]} to {SEEDS[-1]}, {LIMIT} s of CPU. Seconds: "
          "the median over the seeds (> 180: not solved in most). Instructions, conflicts and the cost per conflict: "
          "geometric means of the ratios to MaxCDCL over the seeds both solve. Where neither solves: the best cost and "
          "the lower bound of each seed, ours / MaxCDCL's.\n")
    for lab in a.labels:
        rs = list(runs[lab].values())
        print(f"**{lab}**: binary {sorted({r['binary_sha'] for r in rs})}, commit {sorted({r['commit'] for r in rs})}\n")
        print("| # | instance | family | MaxCDCL solved | MaxCDCL s | solved | s | instructions | conflicts | "
              "per conflict | neither solves: best cost; lower bound |")
        print("|---:|---|---|---:|---:|---:|---:|---:|---:|---:|---|")
        alli, allc = [], []
        for i, (fam, path, _) in enumerate(PROGRESS, 1):
            q = [have.get((path, s)) for s in SEEDS]
            o = [runs[lab].get((path, s)) for s in SEEDS]
            both = [(x, y) for x, y in zip(o, q) if ok(x) and ok(y)]
            ins = [float(x["instructions"]) / float(y["instructions"]) for x, y in both]
            con = [max(1, int(x["conflicts"])) / max(1, int(y["conflicts"])) for x, y in both]
            alli += ins
            allc += con
            per = [u / v for u, v in zip(ins, con)]
            nb = "; ".join(f"s{s}: {x['best'] or '-'} / {y['best'] or '-'}, {x.get('lb') or '-'} / {y.get('lb') or '-'}"
                           for s, x, y in zip(SEEDS, o, q)
                           if x is not None and y is not None and not ok(x) and not ok(y)) or "-"
            mq, mo = [r for r in q if r], [r for r in o if r]
            cells = [str(i), name(path), fam, f"{sum(map(ok, q))} / {len(SEEDS)}", show(med(mq)) if mq else "-",
                     f"{sum(map(ok, o))} / {len(SEEDS)}", show(med(mo)) if mo else "-"]
            cells += [f"{geo(v):.2f}" if v else "-" for v in (ins, con, per)] + [nb]
            print("| " + " | ".join(cells) + " |")
        n_m = sum(ok(have.get((p, s))) for _, p, _ in PROGRESS for s in SEEDS)
        n_o = sum(ok(runs[lab].get((p, s))) for _, p, _ in PROGRESS for s in SEEDS)
        print(f"\nSolved: MaxCDCL {n_m}, {lab} {n_o} of {len(PROGRESS) * len(SEEDS)} runs. Where both solve "
              f"({len(alli)} runs): instructions {geo(alli):.2f}, conflicts {geo(allc):.2f}, per conflict "
              f"{geo([u / v for u, v in zip(alli, allc)]):.2f} of MaxCDCL's.")
        best = {}
        for rows in (have, runs[lab]):
            for (p, _), r in rows.items():
                if r.get("best", "") != "":
                    best[p] = min(best.get(p, math.inf), int(r["best"]))
        wrong = [k for k, r in runs[lab].items() if ok(r) and ok(have.get(k)) and str(r["best"]) != str(have[k]["best"])]
        above = [k for k, r in runs[lab].items() if r.get("lb", "") != "" and int(r["lb"]) > best.get(k[0], math.inf)]
        bad = [r["status"] for r in rs if r["status"] not in ("ok", "timeout")]
        print(f"Optima that differ from MaxCDCL's: {len(wrong)}; lower bounds above a solution's cost: {len(above)}; "
              f"runs with another status: {len(bad)}\n")
    return 0


def do_compare(a):
    have = maxcdcl()
    runs = {lab: {(r["instance"], int(r["seed"])): r for r in D.read(RES / f"c19_progress_{lab}.csv")}
            for lab in a.labels}
    ok = lambda r: r is not None and r["status"] == "ok"  # noqa: E731
    geo = lambda xs: math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")  # noqa: E731
    print("Instructions against MaxCDCL: the geometric mean over the seeds both solve; solved: runs of "
          f"{len(SEEDS)} (MaxCDCL's in the second column).\n")
    print("| instance | MaxCDCL solved | " + " | ".join(a.labels) + " |")
    print("|---|---:|" + "---:|" * len(a.labels))
    allr = {lab: [] for lab in a.labels}
    for fam, path, _ in PROGRESS:
        q = [have.get((path, s)) for s in SEEDS]
        cells = []
        for lab in a.labels:
            o = [runs[lab].get((path, s)) for s in SEEDS]
            ins = [float(x["instructions"]) / float(y["instructions"]) for x, y in zip(o, q) if ok(x) and ok(y)]
            allr[lab] += ins
            cells.append(f"{geo(ins):.2f} ({sum(map(ok, o))})" if ins else f"- ({sum(map(ok, o))})")
        print(f"| {name(path)} | {sum(map(ok, q))} | " + " | ".join(cells) + " |")
    print("| all | " + str(sum(ok(have.get((p, s))) for _, p, _ in PROGRESS for s in SEEDS)) + " | " +
          " | ".join(f"{geo(allr[lab]):.2f} ({sum(ok(r) for r in runs[lab].values())})" for lab in a.labels) + " |")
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
    p = sub.add_parser("report")
    p.add_argument("--labels", nargs="+", required=True)
    p = sub.add_parser("compare")
    p.add_argument("--labels", nargs="+", required=True)
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report, "compare": do_compare}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
