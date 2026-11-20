#!/usr/bin/env python3
"""C35/C37 (20 Nov): does one minute of MaxCDCL predict where MaxACDC's constraints gain?

    python3 -I tools/analysis/c35_trial.py [--limit 60] list
    python3 -I tools/analysis/c35_trial.py [--limit 60] run [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c35_trial.py [--limit 60] report

The user, 20 Nov: "let us start with just a minute and see how good predictor a minute is, and use this as a baseline.
Then we will increase the trial time."; then "Let us first go for 2-minute run and see if the results clearly improve".
MaxCDCL (the fork without switches) with -acdc-conflict-trail, seed 1, --limit seconds of CPU (60, the baseline; 120),
on the 50 instances where both solvers' results are known: C24's five (C26 and C33, an hour each) and the 45 of
C35's screen (5 minutes; C35's hour runs where they exist). Rows go to results/c35_trial.csv, the outputs and trails to
results/raw/c35_trial/ (not committed), with the binary frozen there; for another limit L the label is c35_trialL.

report: per instance, the share of MaxCDCL's conflicts whose partial assignment breaks at least one constraint that
MaxACDC's default keeps (both kinds at budget 2; the encoder's mirror, as tools/analysis/c35_diag.py), in the two
stretches where MaxCDCL refutes: the caps of the opening that fail, and the stretch under the last upper bound of the
minute (after the opening). Beside it the outcome, fixed before the trial (see outcome()).
"""
import argparse
import csv
import shutil
import sys
import time
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c26_phases as C26  # noqa: E402
import c35_hour as H  # noqa: E402
import c35_screen as SCR  # noqa: E402

RES = D.RES
BINARY_SHA = "40a3860d429f"
SEED = 1
LIMIT, LABEL, OUT_CSV, RAW = None, None, None, None


def setup(limit):
    """The label of a trial length: c35_trial for 60 s (the baseline), c35_trialL for L seconds."""
    global LIMIT, LABEL, OUT_CSV, RAW
    LIMIT = limit
    LABEL = "c35_trial" if limit == 60 else f"c35_trial{limit}"
    OUT_CSV = RES / f"{LABEL}.csv"
    RAW = RES / "raw" / LABEL


setup(60)
# C24's five, seed 1, CPU seconds or None (not solved in the hour): MaxCDCL (C26's table) and the default (C33, ns_b2).
FIVE = {"gen-maxcut-reg4-190_s2": (None, 1929), "gen-maxcut-reg4-190_s3": (2581, 1581),
        "gen-maxcut-reg4-160_s3": (1316, 331), "gen-random_support-90_s2": (434, 333), "gen-gnp-d16-120_s1": (349, 369)}


def instances():
    return list(C26.INSTANCES) + SCR.instances()


def name(p):
    return Path(p).name.replace(".wcnf", "").replace(".mc", "")


def trail_of(p):
    return RAW / "trails" / (name(p) + ".trail")


def judge(sx, tx, sy, ty):
    """The outcome, fixed before the trial: gain when only MaxACDC solves or it takes at most 0.9 of MaxCDCL's time;
    loss when only MaxCDCL solves or MaxACDC takes at least 1.1 of its time; even in between; open when neither
    solves."""
    if sy and not sx:
        return "gain"
    if sx and not sy:
        return "loss"
    if not sx:
        return "open"
    r = ty / max(tx, 0.01)
    return "gain" if r <= 0.9 else "loss" if r >= 1.1 else "even"


def outcome(p):
    """(outcome, source): C24's five from C26 and C33; the screen's instances from C35's hour runs where both exist,
    else from the screen."""
    if name(p) in FIVE:
        tx, ty = FIVE[name(p)]
        return judge(tx is not None, tx or 0, ty is not None, ty or 0), "hour (C26, C33)"
    hour = {(r["config"], r["instance"]): r for r in csv.DictReader(open(H.OUT_CSV))} if H.OUT_CSV.exists() else {}
    src, runs = ("hour (C35)", hour) if ("maxcdcl", p) in hour and ("maxacdc", p) in hour else \
        ("5 min (C35)", {(r["config"], r["instance"]): r for r in csv.DictReader(open(SCR.OUT_CSV))})
    x, y = runs[("maxcdcl", p)], runs[("maxacdc", p)]
    return judge(x["status"] == "ok", float(x["user"] or 0), y["status"] == "ok", float(y["user"] or 0)), src


def load():
    return {r["instance"]: r for r in csv.DictReader(open(OUT_CSV))} if OUT_CSV.exists() else {}


def do_list(a):
    done = load()
    print(f"{len(instances())} instances, {sum(1 for p in instances() if p not in done)} to run:")
    for p in instances():
        o, src = outcome(p)
        print(f"  {name(p):34s} {o:5s} ({src})")
    return 0


def do_run(a):
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    (RAW / "trails").mkdir(parents=True, exist_ok=True)
    frozen = RAW / "maxacdc"
    bsha = D.sha(a.binary)
    if bsha != BINARY_SHA:
        sys.exit(f"{a.binary} is {bsha}; this label is {BINARY_SHA}")
    if frozen.exists() and D.sha(frozen) != bsha:
        sys.exit(f"{frozen} holds another binary; a label belongs to one binary")
    if not frozen.exists():
        shutil.copy2(a.binary, frozen)
    D.check_label(RAW, dict(binary=bsha, limit=LIMIT, seed=SEED, instances=instances()))
    done = load()
    todo = [p for p in instances() if p not in done]
    print(f"{len(todo)} runs ({bsha}), up to {a.jobs} at a time", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()

    def task(p):
        row = D.run_one(frozen, p, [f"-acdc-conflict-trail={trail_of(p)}"], SEED, LIMIT, RAW / "out")
        row.update(group=LABEL, family=SCR.family(p) if p in SCR.instances() else C26.family(p), instance=p,
                   config="maxcdcl", seed=SEED, limit=LIMIT, binary_sha=bsha, commit=cm)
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
                print(f"  {k}/{len(todo)} {name(row['instance']):34s} {row['status']:8s} {float(row['user'] or 0):5.1f} s, "
                      f"conflicts {row['conflicts']}, {time.time() - t0:.0f} s in all", flush=True)
    return 0


def shares(p, tr):
    """(conflicts, (broken, of) in the failed caps, (broken, of) under the last upper bound): conflicts whose partial
    assignment breaks at least one constraint the default keeps (the mirror of c35_diag.screen)."""
    import c20_trail as T
    import c25_usefulness as U
    import c33_nonstrict as Z
    n, f, _, C, N, _ = Z.both(p)
    kC, _ = U.kept(C, [Z.size(c) for c in C], 2 * f)
    kN, _ = U.kept(N, [Z.size(c) for c in N], 2 * f)
    _, ubs, _, vals = T.read_trail(tr, n)
    br = (T.broken(vals, [C[j] for j in kC]) > 0) | (T.broken(vals, [N[j] for j in kN]) > 0)
    op, _, _ = T.phases(ubs)
    failed = op & (ubs < ubs[op].max()) if op.any() else op
    last = (~op) & (ubs == ubs[-1])
    return len(ubs), (int(br[failed].sum()), int(failed.sum())), (int(br[last].sum()), int(last.sum()))


def separation(vals):
    """vals: [(outcome, share)]. For gains against the rest (losses and even) and against losses alone: the chance
    that a gain has the higher share (ties count half), and the fewest errors of a rule 'gain when share >= t' with
    the thresholds t that reach it."""
    out = []
    for rest in (("loss", "even"), ("loss",)):
        g = [s for o, s in vals if o == "gain"]
        r = [s for o, s in vals if o in rest]
        if not g or not r:
            continue
        auc = sum(1.0 if x > y else 0.5 if x == y else 0.0 for x in g for y in r) / (len(g) * len(r))
        best, ts = None, []
        for t in sorted(set(g + r)):
            err = sum(1 for x in g if x < t) + sum(1 for y in r if y >= t)
            if best is None or err < best:
                best, ts = err, [t]
            elif err == best:
                ts.append(t)
        out.append((" and ".join(rest), len(g), len(r), auc, best, min(ts), max(ts)))
    return out


def do_report(a):
    runs = load()
    print("| instance | outcome (source) | MaxCDCL in the minute | conflicts | failed caps: share (conflicts) | "
          "last upper bound: share (conflicts) | both |")
    print("|---|---|---|---:|---:|---:|---:|")
    meas = {"failed caps": [], "last upper bound": [], "both": []}
    for p in instances():
        o, src = outcome(p)
        r = runs.get(p)
        if r is None or not trail_of(p).exists():
            print(f"| `{name(p)}` | {o} ({src}) | not run | | | | |")
            continue
        m, (b1, n1), (b2, n2) = shares(p, trail_of(p))

        def cell(b, k):
            return f"{100 * b / k:.1f}% ({k:,})" if k else "-"
        for key, (b, k) in (("failed caps", (b1, n1)), ("last upper bound", (b2, n2)), ("both", (b1 + b2, n1 + n2))):
            if k:
                meas[key].append((o, 100 * b / k))
        solved = "solved" if r["status"] == "ok" else f"best {r['best'] or '-'}"
        print(f"| `{name(p)}` | {o} ({src}) | {solved} | {m:,} | {cell(b1, n1)} | {cell(b2, n2)} | "
              f"{cell(b1 + b2, n1 + n2)} |")
    print("\n| share | gains against | gains, others | chance a gain has the higher share | fewest errors | "
          "at thresholds |")
    print("|---|---|---:|---:|---:|---|")
    for key, vals in meas.items():
        for rest, ng, nr, auc, err, t0, t1 in separation(vals):
            print(f"| {key} | {rest} | {ng}, {nr} | {auc:.2f} | {err} | {t0:.1f}% to {t1:.1f}% |")
    return 0


def do_compare(a):
    """The combined share (failed caps and last upper bound together) of every trial length on disk, side by side,
    and how well each separates the gains."""
    limits = []
    for lim in (60, 120, 180, 300):
        setup(lim)
        if OUT_CSV.exists():
            limits.append(lim)
    cols, meas = {}, {}
    for lim in limits:
        setup(lim)
        runs, meas[lim] = load(), []
        for p in instances():
            if p in runs and trail_of(p).exists():
                _, (b1, n1), (b2, n2) = shares(p, trail_of(p))
                k = n1 + n2
                solved = runs[p]["status"] == "ok"
                cols[(lim, p)] = (100 * (b1 + b2) / k if k else None, n2, solved)
                if k:
                    meas[lim].append((outcome(p)[0], 100 * (b1 + b2) / k))
                    if not solved:  # only here is there a decision to make
                        meas.setdefault((lim, "open"), []).append((outcome(p)[0], 100 * (b1 + b2) / k))
    print("| instance | outcome | " + " | ".join(f"{lim} s: both (last upper bound's conflicts)" for lim in limits) + " |")
    print("|---|---|" + "---:|" * len(limits))
    for p in instances():
        cells = []
        for lim in limits:
            v = cols.get((lim, p))
            cells.append("-" if v is None or v[0] is None else
                         f"{v[0]:.1f}% ({v[1]:,}){', solved' if v[2] else ''}")
        print(f"| `{name(p)}` | {outcome(p)[0]} | " + " | ".join(cells) + " |")
    print("\n| trial | gains against | gains, others | chance a gain has the higher share | fewest errors | at thresholds |")
    print("|---|---|---:|---:|---:|---|")
    for lim in limits:
        for rest, ng, nr, auc, err, t0, t1 in separation(meas[lim]):
            print(f"| {lim} s | {rest} | {ng}, {nr} | {auc:.2f} | {err} | {t0:.1f}% to {t1:.1f}% |")
    for lim in limits:
        for rest, ng, nr, auc, err, t0, t1 in separation(meas.get((lim, "open"), [])):
            print(f"| {lim} s, only those MaxCDCL does not solve in the trial | {rest} | {ng}, {nr} | {auc:.2f} | "
                  f"{err} | {t0:.1f}% to {t1:.1f}% |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--limit", type=int, default=60, help="CPU seconds per run (60, the baseline; 120)")
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("list")
    p = sub.add_parser("run")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    p.add_argument("--binary", default=str(D.REPO / "solver" / "maxacdc" / "code" / "simp" / "maxacdc"))
    sub.add_parser("report")
    sub.add_parser("compare")
    a = ap.parse_args(argv[1:])
    setup(a.limit)
    return {"list": do_list, "run": do_run, "report": do_report, "compare": do_compare}.get(
        a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
