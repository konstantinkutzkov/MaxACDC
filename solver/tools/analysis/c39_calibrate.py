#!/usr/bin/env python3
"""C39, experiment 1 (20 Nov): the calibration. Do the trial's measures predict where the constraints gain?

    python3 -I tools/analysis/c39_calibrate.py [--limit 60] list
    python3 -I tools/analysis/c39_calibrate.py [--limit 60] run [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c39_calibrate.py [--limit 60] report

MaxACDC with its default's switches and -acdc-trial=<limit> -acdc-trial-observe -acdc-trial-probes=1000 (the
dormant constraints, the conflict check and the lookahead probes; notes/c39_design.md), seed 1, limit + 1 s of
CPU so that the trial ends and prints its line, on the 50 instances of C35's trials with the outcomes fixed
before them (tools/analysis/c35_trial.py: outcome). The search is MaxCDCL's; the copies of the probes run
beside it. Rows go to results/c39_cal<limit>.csv, the outputs to results/raw/c39_cal<limit>/ (not committed).

report: per instance, from the line `c acdc-trial {...}`: the conflict share (the opening's failed caps and the
last upper bound together), and the share of the probed open nodes that the constraints close (a dormant
clause false at the node, propagation, or the lookahead), in the failed caps, under the last upper bound and in
both. The control must close none. Then how well each measure separates the gains (c35_trial.separation).
"""
import argparse
import csv
import json
import shutil
import sys
import time
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c26_phases as C26  # noqa: E402
import c35_screen as SCR  # noqa: E402
import c35_trial as TR  # noqa: E402

RES = D.RES
SEED = 1
LIMIT, LABEL, OUT_CSV, RAW = None, None, None, None


def setup(limit, tag=""):
    global LIMIT, LABEL, OUT_CSV, RAW
    LIMIT = limit
    LABEL = f"c39_cal{limit}{tag}"
    OUT_CSV = RES / f"{LABEL}.csv"
    RAW = RES / "raw" / LABEL


def flags():
    return SCR.DEFAULT + [f"-acdc-trial={LIMIT}", "-acdc-trial-observe", "-acdc-trial-probes=1000"]


def load():
    return {r["instance"]: r for r in csv.DictReader(open(OUT_CSV))} if OUT_CSV.exists() else {}


def do_list(a):
    done = load()
    print(f"{len(TR.instances())} instances, {sum(1 for p in TR.instances() if p not in done)} to run")
    return 0


def do_run(a):
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    frozen = RAW / "maxacdc"
    bsha = D.sha(a.binary)
    if frozen.exists() and D.sha(frozen) != bsha:
        sys.exit(f"{frozen} holds another binary; a label belongs to one binary")
    if not frozen.exists():
        shutil.copy2(a.binary, frozen)
    D.check_label(RAW, dict(binary=bsha, limit=LIMIT, seed=SEED, flags=flags(), instances=TR.instances()))
    done = load()
    todo = [p for p in TR.instances() if p not in done]
    print(f"{len(todo)} runs ({bsha}), up to {a.jobs} at a time", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()

    def task(p):
        row = D.run_one(frozen, p, flags(), SEED, LIMIT + 1, RAW / "out")
        row.update(group=LABEL, family=SCR.family(p) if p in SCR.instances() else C26.family(p), instance=p,
                   config="trial", seed=SEED, limit=LIMIT + 1, binary_sha=bsha, commit=cm)
        return row

    k = 0
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        running, queue = {}, list(todo)
        while queue or running:
            while queue and len(running) < a.jobs:
                p = queue.pop(0)
                running[ex.submit(task, p)] = p
            fin, _ = wait(running, return_when=FIRST_COMPLETED)
            for f in fin:
                running.pop(f)
                row = f.result()
                k += 1
                D.append(OUT_CSV, [row], D.FIELDS)
                print(f"  {k}/{len(todo)} {TR.name(row['instance']):34s} {row['status']:8s} "
                      f"{float(row['user'] or 0):5.1f} s, {time.time() - t0:.0f} s in all", flush=True)
    return 0


def trial_line(p):
    out = RAW / "out" / D.raw_name(p, SEED)
    if not out.exists():
        return None
    for line in open(out):
        if line.startswith("c acdc-trial "):
            return json.loads(line[len("c acdc-trial "):])
    return None


def closed(a):
    """The share of the probed open nodes that the constraints close: [probes, broken, propagation, lookahead,
    open]."""
    return 100 * (a[1] + a[2] + a[3]) / a[0] if a[0] else None


def do_report(a):
    runs = load()
    base = {r["instance"]: r for r in csv.DictReader(open(RES / "c35_trial.csv"))}  # MaxCDCL, C35's 60 s trial
    meas = {"conflict share": [], "probes: failed caps": [], "probes: last upper bound": [], "probes: both": [],
            "weighted: failed caps": [], "weighted: last upper bound": [], "weighted: both": []}
    cost = []
    wrows = []
    print("| instance | outcome | conflict share | probes closed: failed caps | last upper bound | both | "
          "probes lost | copies' CPU | peak memory, MB: MaxCDCL / with the trial |")
    print("|---|---|---:|---:|---:|---:|---:|---:|---:|")
    for p in TR.instances():
        o, _ = TR.outcome(p)
        d = trial_line(p) if p in runs else None
        if d is None:
            print(f"| `{TR.name(p)}` | {o} | not run | | | | | |")
            continue
        both = [x + y for x, y in zip(d["probes_failed_caps"], d["probes_last_ub"])]
        cs = 100 * d["share_both"]
        vals = {"conflict share": cs, "probes: failed caps": closed(d["probes_failed_caps"]),
                "probes: last upper bound": closed(d["probes_last_ub"]), "probes: both": closed(both)}
        if "weight_last_ub" in d:  # the probes weighed by their subtrees (C39, step 3b)
            wf, wl = d["weight_failed_caps"], d["weight_last_ub"]
            wb = [wf[0] + wl[0], wf[1] + wl[1]]
            pct = lambda w: 100 * w[1] / w[0] if w[0] else None  # noqa: E731
            vals.update({"weighted: failed caps": pct(wf), "weighted: last upper bound": pct(wl),
                         "weighted: both": pct(wb)})
            wrows.append((TR.name(p), o, wf, wl, d.get("root_probes"), d.get("subtrees_unfinished")))
        for k, v in vals.items():
            if v is not None:
                meas[k].append((o, v))

        def cell(a_, v):
            return f"{v:.1f}% of {a_[0]}" if v is not None else "-"
        r, b0 = runs[p], base.get(p)
        m1 = int(r["rss"] or 0) / 2**20
        m0 = int(b0["rss"] or 0) / 2**20 if b0 else float("nan")
        trial_cpu = min(float(r["user"] or 0) - d["probe_child_seconds"], LIMIT)
        cost.append((d["probe_child_seconds"], trial_cpu, m0, m1))
        print(f"| `{TR.name(p)}` | {o} | {cs:.1f}% | {cell(d['probes_failed_caps'], vals['probes: failed caps'])} | "
              f"{cell(d['probes_last_ub'], vals['probes: last upper bound'])} | {cell(both, vals['probes: both'])} | "
              f"{d['probe_fail']} | {d['probe_child_seconds']:.1f} s | {m0:.0f} / {m1:.0f} |")
    if wrows:
        print("\n| instance | outcome | weighted, failed caps: closed / all conflicts below the probes | "
              "last upper bound | root probes left out | subtrees still open |")
        print("|---|---|---:|---:|---:|---:|")
        for nm, o, wf, wl, roots, unf in wrows:
            f = lambda w: f"{w[1]:,} / {w[0]:,} ({100 * w[1] / w[0]:.1f}%)" if w[0] else "-"  # noqa: E731
            print(f"| `{nm}` | {o} | {f(wf)} | {f(wl)} | {roots} | {unf} |")
    print("\n| measure | gains against | gains, others | chance a gain has the higher value | fewest errors | "
          "at thresholds |")
    print("|---|---|---:|---:|---:|---|")
    for k, vals in meas.items():
        for rest, ng, nr, auc, err, t0, t1 in TR.separation(vals):
            print(f"| {k} | {rest} | {ng}, {nr} | {auc:.2f} | {err} | {t0:.1f}% to {t1:.1f}% |")
    if cost:  # the copies' CPU against the trial's own CPU, and the peak memory against MaxCDCL's
        ov = sorted(c / t for c, t, _, _ in cost if t > 0)
        mr = sorted(m1 / m0 for _, _, m0, m1 in cost if m0 == m0 and m0 > 0)
        print(f"\ncost: the copies' CPU over the trial's own, median {100 * ov[len(ov) // 2]:.1f}%, largest "
              f"{100 * ov[-1]:.1f}%; peak memory over MaxCDCL's, median {mr[len(mr) // 2]:.2f}, largest {mr[-1]:.2f}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--limit", type=int, default=60, help="the trial's CPU seconds")
    ap.add_argument("--tag", default="", help="a label suffix for another binary (w: the subtree weights)")
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("list")
    p = sub.add_parser("run")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    p.add_argument("--binary", default=str(D.REPO / "solver" / "maxacdc" / "code" / "simp" / "maxacdc"))
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    setup(a.limit, a.tag)
    return {"list": do_list, "run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
