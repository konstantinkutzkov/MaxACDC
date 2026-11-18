#!/usr/bin/env python3
"""C24, step 1 (18 Nov): the candidates of the hard panel, from the data on disk; no solver runs
(solver/PLAN.md, C24).

    python3 -I tools/analysis/c24_panel.py list [--per-group 2] [--csv OUT]
    python3 -I tools/analysis/c24_panel.py run [--per-group 3] [--seeds-in-window 2 3] [--limit 3600] [--jobs 6]

The panel (C24) is about 15 instances that MaxCDCL needs 5 minutes to an hour for, and a few it does not solve in an
hour. Its candidates, by a fixed rule:
  1. Every instance MaxCDCL has already run for an hour (results/c20_frontier.csv, the 14 larger reg4, sbm and
     random_support instances; pm1s_100.1, results/c20_single_pm1s1.csv): their hour is known.
  2. From MaxCDCL's 3-minute runs (results/c19_maxcdcl.csv, seed 1), per group of instances (the family, and for the
     MaxSAT Evaluation's maxcut its subdirectory): the instances it does not solve in 180 s but holds a solution for,
     the smallest relative gap (best - lower bound) / best first, up to --per-group. The lower bound is the opening's
     last failed cap, so the order is rough. Groups already in 1 are left out.
  3. The leads of the C20 report (notes/c20_analysis_report.md, §3), whatever their state at 3 minutes:
     frb40-19-3 (no solution at 3 minutes; an older build with every constraint solved it in 56 s), logic-synthesis
     alu4.b and e64.b, HanLin's spinglass5_1, _3 and _6.
Groups with no solution at 3 minutes on any instance (ramsey, biqmac-pm1d) are left out: MaxCDCL finds nothing there
for its bound, so their hour says little about the proof.

run (C24, step 2; the user, 18 Nov: "Yes, commit and start the runs. In fact, you can count with something like 7-8
hours, so you can even extend the set of candidates"): MaxCDCL (the fork without switches; a frozen copy of the binary)
for an hour on every candidate without an hour run, seed 1, the report's leads first; then, to see how much the hour
moves with the seed, the --seeds-in-window on the instances whose hour run MaxCDCL solves in 5 minutes to an hour. A
pair (instance, seed) that MaxCDCL has already solved (the store) or run for an hour is not run again. Rows go to
results/<label>.csv (label c24_maxcdcl), the complete outputs to results/raw/<label>/out/ (not committed); a solved run
also goes to the store (results/maxcdcl_baseline.csv, source c24_panel). --first N runs only the next N: one at a time,
with the user's word before each (the user, 18 Nov: "One at a time means that you stop and ask me when to continue
after each single run"), or a trial under another label.
"""
import argparse
import csv
import shutil
import sys
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402

RES = D.RES
LEADS = ("frb40-19-3.partial", "normalized-alu4.b.opb.msat", "normalized-e64.b.opb.msat", "spinglass5_1.pm3",
         "spinglass5_3.pm3", "spinglass5_6.pm3")
HOUR_RUNS = (("c20_frontier.csv", "maxcdcl"), ("c20_single_pm1s1.csv", "maxcdcl"))
# every hour run of MaxCDCL on disk, any seed: (file, configuration)
ALL_HOUR_RUNS = HOUR_RUNS + (("c20_single_reg4-190-s3-seeds.csv", "maxcdcl"),)


def group(r):
    """The family, and for the maxcut family of the MaxSAT Evaluation its subdirectory (random, bipartite, ...)."""
    if r["family"] == "maxcut":
        return f"maxcut/{Path(r['instance']).parent.name}"
    if r["family"].startswith("gen-"):
        return Path(r["instance"]).parent.name  # the size: gen-gnp-d16-120, gen-maxcut-reg3-280, ...
    return r["family"]


def gap(r):
    b, lb = int(r["best"]), int(r["lb"] or 0)
    return (b - lb) / max(1, b)


def candidates(per_group, rows3, hour):
    """[(group, instance, reason, row of the 3-minute run or None)]"""
    out = [(group(dict(family=r.get("family", ""), instance=p)) if r.get("family") else "hour run", p,
            f"hour run: {'solved in ' + format(float(r['user']), '.0f') + ' s' if r['status'] == 'ok' else 'not solved'}",
            None) for p, r in hour.items()]
    hour_groups = {group(r) for r in rows3 if r["instance"] in hour}
    by = {}
    for r in rows3:
        if r["instance"] in hour:
            continue
        name = Path(r["instance"]).name.replace(".wcnf", "")
        if name in LEADS:
            out.append((group(r), r["instance"], "a lead of the C20 report", r))
            continue
        if r["status"] != "ok" and r["best"] and group(r) not in hour_groups:
            by.setdefault(group(r), []).append(r)
    taken = {p for _, p, _, _ in out}
    for g, rs in sorted(by.items()):
        for r in sorted(rs, key=lambda r: (gap(r), r["instance"]))[:per_group]:
            if r["instance"] not in taken:
                out.append((g, r["instance"], f"not solved in 180 s, gap {gap(r):.0%}", r))
    return out


def load():
    rows3 = [r for r in D.read(D.MAXCDCL_CSV) if r["seed"] == "1"]
    fam = {r["instance"]: r["family"] for r in rows3}
    hour = {}
    for f, cfg in HOUR_RUNS:
        for r in D.read(RES / f):
            if r["config"] == cfg and int(r["seed"]) == 1:
                hour[r["instance"]] = dict(r, family=fam.get(r["instance"], r.get("family", "")))
    return rows3, hour


def run_list(cands, hour, seeds, done):
    """(instance, seed) to run: the candidates without an hour run (the leads first), then the extra seeds on the
    instances MaxCDCL solves in 5 minutes to an hour; none that is in done."""
    first = [(p, 1) for _, p, why, _ in cands if not why.startswith("hour run")]
    first.sort(key=lambda j: 0 if Path(j[0]).name.replace(".wcnf", "") in LEADS else 1)
    window = [p for p, r in hour.items() if r["status"] == "ok" and 300 <= float(r["user"]) <= 3600]
    out = []
    for j in first + [(p, s) for p in window for s in seeds]:
        if j not in done and j not in out:
            out.append(j)
    return out


def do_list(a):
    rows3, hour = load()
    cands = candidates(a.per_group, rows3, hour)
    new = [c for c in cands if not c[2].startswith("hour run")]
    print(f"{len(cands)} candidates: {len(cands) - len(new)} with MaxCDCL's hour known, {len(new)} to run for an hour "
          f"(at most {len(new)} CPU-hours, about {len(new) / 6:.1f} hours with 6 jobs)\n")
    print("| group | instance | why | MaxCDCL at 3 minutes: best, lower bound |")
    print("|---|---|---|---|")
    for g, p, why, r in cands:
        state = "" if r is None else (f"{r['best'] or 'none'}, {r['lb'] or '-'}" if r["status"] != "ok"
                                      else f"solved in {float(r['user']):.0f} s")
        print(f"| {g} | {Path(p).name.replace('.wcnf', '')} | {why} | {state} |")
    if a.csv:
        with open(a.csv, "w", newline="") as fh:
            w = csv.writer(fh)
            w.writerow(["group", "instance", "why", "status_3min", "best_3min", "lb_3min"])
            for g, p, why, r in cands:
                w.writerow([g, p, why, *(("", "", "") if r is None else (r["status"], r["best"], r["lb"]))])
    return 0


def do_run(a):
    rows3, hour = load()
    cands = candidates(a.per_group, rows3, hour)
    out_csv, raw = RES / f"{a.label}.csv", RES / "raw" / a.label
    (raw / "out").mkdir(parents=True, exist_ok=True)
    frozen = raw / "maxacdc"
    bsha = D.sha(a.binary)
    if frozen.exists() and D.sha(frozen) != bsha:
        sys.exit(f"{frozen} holds another binary; a label belongs to one binary")
    if not frozen.exists():
        shutil.copy2(a.binary, frozen)
    done = {(r["instance"], int(r["seed"])) for r in D.read(out_csv)}
    for f, cfg in ALL_HOUR_RUNS:
        done |= {(r["instance"], int(r["seed"])) for r in D.read(RES / f) if r["config"] == cfg}
    done |= set(D.stored_by_path())
    todo = run_list(cands, hour, a.seeds_in_window, done)
    if a.first:
        todo = todo[:a.first]
    D.check_label(raw, dict(binary=bsha, limit=a.limit, per_group=a.per_group, seeds_in_window=a.seeds_in_window))
    print(f"{len(todo)} runs of MaxCDCL ({bsha}), {a.limit} s of CPU each, {a.jobs} at a time", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()
    fam = {r["instance"]: r["family"] for r in rows3}

    def task(j):
        path, seed = j
        row = D.run_one(frozen, path, [], seed, a.limit, raw / "out")
        row.update(group="c24_panel", family=fam.get(path, ""), instance=path, config="plain", seed=seed,
                   limit=a.limit, binary_sha=bsha, commit=cm)
        return row

    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        futures = [ex.submit(task, j) for j in todo]  # the pool starts them in this order
        for k, f in enumerate(as_completed(futures), 1):
            row = f.result()
            D.append(out_csv, [row], D.FIELDS)
            if row["status"] == "ok" and (row["instance"], row["seed"]) not in D.stored_by_path():
                srow = {x: row.get(x, "") for x in D.mb.FIELDS}
                srow.update(path=row["instance"], optimum=row["best"], source="c24_panel")
                D.mb.append([srow])
            print(f"  {k}/{len(todo)} {Path(row['instance']).name[:36]:36s} s{row['seed']} {row['status']:8s} "
                  f"{float(row['user'] or 0):7.1f} s, best {row['best'] or '-'}, {time.time() - t0:.0f} s in all",
                  flush=True)
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    p = sub.add_parser("list")
    p.add_argument("--per-group", type=int, default=2)
    p.add_argument("--csv")
    p = sub.add_parser("run")
    p.add_argument("--binary", default=str(D.g.DEFAULT_BINARY))
    p.add_argument("--label", default="c24_maxcdcl")
    p.add_argument("--per-group", type=int, default=3)
    p.add_argument("--seeds-in-window", type=int, nargs="*", default=[2, 3])
    p.add_argument("--limit", type=int, default=3600)
    p.add_argument("--first", type=int, help="only the next N runs (one at a time, or a trial)")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    a = ap.parse_args(argv[1:] if len(argv) > 1 else ["list"])
    return {"list": do_list, "run": do_run}[a.cmd or "list"](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
