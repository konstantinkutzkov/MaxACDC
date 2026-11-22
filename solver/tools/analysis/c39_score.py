#!/usr/bin/env python3
"""C39 (20 Nov): the trial's measures scored by the instances solved within the hour.

    python3 -I tools/analysis/c39_score.py

The user, 20 Nov: "our goal is to solve more problems in one hour"; "We want a solver that is better on large
instances, and we can afford to do some testing before we decide if constraints should be used or not."

The hard instances: C24's five (an hour each, seeds 1 to 4) and the 23 of C35's hour runs (seed 1). Per instance, the
share of its seeds that each solver solves within the hour: MaxCDCL (the fork without switches) and MaxACDC's default
(both kinds at a budget of 2 each; C33's ns_b2 on C24's five). A rule attaches the constraints when a trial measure
reaches a threshold t. Its count is the sum over the hard instances of MaxACDC's share where it attaches and MaxCDCL's
where it does not. This assumes that a run that attaches after the trial does as MaxACDC from the start, and a run that
does not attach does as MaxCDCL; the trial's own cost (under 5% of its CPU) is left out.

The measures, all from seed 1: the conflict share of MaxCDCL's recorded conflicts at 60 and 120 s (c35_trial,
c35_trial120; the failed caps and the last upper bound together), and from the dormant trial of 60 s (c39_cal60) the
conflict share counted in the solver and the share of the probed open nodes that the constraints close, and the probes
weighed by their subtrees (c39_cal60w). The thresholds are fitted on the same instances; nothing is held out.

The other 22 instances of C35's screen (both solvers solve them in 5 minutes) change no count; for each rule the report
gives how many of them it attaches and the time it costs or saves there (the screen's runs).
"""
import csv
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c35_hour as H  # noqa: E402
import c35_screen as SCR  # noqa: E402
import c35_trial as TR  # noqa: E402
import c39_calibrate as CAL  # noqa: E402

RES = D.RES
# MaxCDCL's hour runs of C24's five (seeds 1 to 4) and MaxACDC's default on them (C33, ns_b2).
FIVE_SOURCES = (("c20_frontier", "maxcdcl", "maxcdcl"), ("c24_maxcdcl", "plain", "maxcdcl"),
                ("c20_single_reg4-190-s3-seeds", "maxcdcl", "maxcdcl"), ("c26_phases", "maxcdcl", "maxcdcl"),
                ("c33_runs", "ns_b2", "maxacdc"))
SHORT = {"conflict share, recorded, 60 s": "share 60 s", "conflict share, recorded, 120 s": "share 120 s",
         "conflict share, in the solver, 60 s": "share in solver 60 s",
         "probes closed, failed caps, 60 s": "probes, caps", "probes closed, last upper bound, 60 s": "probes, last UB",
         "probes closed, both, 60 s": "probes, both", "probes weighed, last upper bound, 60 s": "weighed, last UB",
         "probes weighed, both, 60 s": "weighed, both"}


def hour_runs():
    """{(name, solver): {seed: CPU seconds, or None when the hour ran out}}."""
    runs = {}

    def add(row, solver):
        t = float(row["user"]) if row["status"] == "ok" else None
        runs.setdefault((TR.name(row["instance"]), solver), {})[int(row["seed"])] = t
    for f, cfg, solver in FIVE_SOURCES:
        for r in csv.DictReader(open(RES / f"{f}.csv")):
            if r["config"] == cfg and int(r["limit"]) == 3600 and TR.name(r["instance"]) in TR.FIVE:
                add(r, solver)
    for r in csv.DictReader(open(H.OUT_CSV)):
        add(r, r["config"])
    return runs


def screen_runs():
    """{(name, solver): CPU seconds or None}, C35's 5-minute screen."""
    return {(TR.name(r["instance"]), r["config"]): float(r["user"]) if r["status"] == "ok" else None
            for r in csv.DictReader(open(SCR.OUT_CSV))}


def measures():
    """{measure: {name: value in %}}, seed 1 of each trial."""
    out = {k: {} for k in SHORT}
    for lim in (60, 120):
        TR.setup(lim)
        for p in TR.instances():
            if TR.trail_of(p).exists():
                _, (b1, n1), (b2, n2) = TR.shares(p, TR.trail_of(p))
                if n1 + n2:
                    out[f"conflict share, recorded, {lim} s"][TR.name(p)] = 100 * (b1 + b2) / (n1 + n2)
    for tag in ("", "w"):
        CAL.setup(60, tag)
        for p in TR.instances():
            d, nm = CAL.trial_line(p), TR.name(p)
            if d is None:
                continue
            if tag == "":
                out["conflict share, in the solver, 60 s"][nm] = 100 * d["share_both"]
                both = [x + y for x, y in zip(d["probes_failed_caps"], d["probes_last_ub"])]
                for k, a in (("failed caps", d["probes_failed_caps"]), ("last upper bound", d["probes_last_ub"]),
                             ("both", both)):
                    if CAL.closed(a) is not None:
                        out[f"probes closed, {k}, 60 s"][nm] = CAL.closed(a)
            else:
                wf, wl = d["weight_failed_caps"], d["weight_last_ub"]
                for k, w in (("last upper bound", wl), ("both", [wf[0] + wl[0], wf[1] + wl[1]])):
                    if w[0]:
                        out[f"probes weighed, {k}, 60 s"][nm] = 100 * w[1] / w[0]
    return out


def solved_share(runs, nm, solver):
    d = runs.get((nm, solver), {})
    return sum(t is not None for t in d.values()) / len(d) if d else 0.0


def windows(hard, cd, ac, vals):
    """[(count, low, high, attached)]: for each threshold window (low, high], the expected solved count of the rule
    'attach when the value is at least t' for t in it. Instances without a value are never attached."""
    pts = sorted({vals[nm] for nm in hard if nm in vals})
    out = []
    for i in range(len(pts) + 1):
        lo = pts[i - 1] if i else -math.inf
        hi = pts[i] if i < len(pts) else math.inf
        att = {nm for nm in hard if nm in vals and vals[nm] >= hi}
        n = sum(ac[nm] if nm in att else cd[nm] for nm in hard)
        if out and abs(out[-1][0] - n) < 1e-9:  # adjacent windows with the same count are one window; its
            out[-1] = (n, out[-1][1], hi, att)  # attached set is the one at its top, the fewest
        else:
            out.append((n, lo, hi, att))
    return out


def easy_cost(easy, scr, vals, t):
    """(attached, geometric mean of the time against MaxCDCL's) on the instances both solve in the screen."""
    logs, k = [], 0
    for nm in easy:
        x, y = scr.get((nm, "maxcdcl")), scr.get((nm, "maxacdc"))
        if x is None or y is None:
            continue
        att = nm in vals and vals[nm] >= t
        k += att
        logs.append(math.log(max(y, 0.01) / max(x, 0.01)) if att else 0.0)
    return k, math.exp(sum(logs) / len(logs)) if logs else float("nan")


def main(argv):
    runs, scr, meas = hour_runs(), screen_runs(), measures()
    hard = list(TR.FIVE) + sorted({TR.name(r["instance"]) for r in csv.DictReader(open(H.OUT_CSV))})
    easy = [TR.name(p) for p in TR.instances() if TR.name(p) not in hard]
    cd = {nm: solved_share(runs, nm, "maxcdcl") for nm in hard}
    ac = {nm: solved_share(runs, nm, "maxacdc") for nm in hard}

    def frac(nm, s):
        d = runs.get((nm, s), {})
        return f"{sum(t is not None for t in d.values())}/{len(d)}"
    cols = list(SHORT)
    print("| instance | solved in the hour: MaxCDCL | MaxACDC | " + " | ".join(SHORT[k] for k in cols) + " |")
    print("|---|---:|---:|" + "---:|" * len(cols))
    for nm in hard:
        cells = [f"{meas[k][nm]:.1f}" if nm in meas[k] else "-" for k in cols]
        mark = " **(decides)**" if cd[nm] != ac[nm] else ""
        print(f"| `{nm}`{mark} | {frac(nm, 'maxcdcl')} | {frac(nm, 'maxacdc')} | " + " | ".join(cells) + " |")
    n0, n1 = sum(cd.values()), sum(ac.values())
    best = sum(max(cd[nm], ac[nm]) for nm in hard)
    print(f"\nexpected solved of {len(hard)} (seeds averaged): always MaxCDCL {n0:.2f}, always MaxACDC {n1:.2f}, "
          f"the better per instance {best:.2f}")
    print("\n| measure | best count | threshold windows with it (width) | attached hard instances | "
          "easy instances attached, time against MaxCDCL there |")
    print("|---|---:|---|---|---|")
    for k in cols:
        w = windows(hard, cd, ac, meas[k])
        top = max(c for c, _, _, _ in w)
        bw = [x for x in w if abs(x[0] - top) < 1e-9]
        span = "; ".join(f"({lo:.1f}, {hi:.1f}] ({hi - lo:.1f})" for _, lo, hi, _ in bw)
        widest = max(bw, key=lambda x: x[2] - x[1])
        att = ", ".join(f"`{nm}`" for nm in hard if nm in widest[3]) or "none"
        ke, re = easy_cost(easy, scr, meas[k], widest[2])
        print(f"| {k} | {top:.2f} | {span} | {att} | {ke} of {len(easy)}, {re:.2f} |")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
