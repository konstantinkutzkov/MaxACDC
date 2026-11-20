#!/usr/bin/env python3
"""C35 (20 Nov): does the share of MaxCDCL's first conflicts that break a constraint predict where the constraints gain?

    python3 -I tools/analysis/c35_early.py

The user, 20 Nov: "So, solution density is the best predictor if constraints will work. Many forced variables means a
smaller solution set. An early sampling estimator can thus be used". No runs: the conflict trails of C20 (MaxCDCL's own
search, without our constraints; results/raw/c20_trail/) on the seven Max 2-SAT and Max-Cut instances of the progress
set and on pm1s_100.1 (seeds 1 to 3). The constraints are those that C20's settings keep (Lemma 2.4', budget 1; the
mirror of tools/analysis/c25_usefulness.py), and every constraint. Beside them, the gain that C20 measured for those
settings (MaxACDC's instructions divided by MaxCDCL's, 10 seeds; notes/results.md).

Table 1: the share of the conflicts whose partial assignment breaks at least one constraint, over the first 1,000, 5,000
and 20,000 conflicts and over the parts of the run (tools/analysis/c20_trail.py, phases: the opening is MaxCDCL's
search under its caps until the first solution).
Table 2: the same share for the kept constraints under each upper bound that holds for at least 1,000 conflicts, with
the median number of variables set at a conflict.
"""
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c20_trail as T  # noqa: E402
import c25_usefulness as U  # noqa: E402

GAIN = {"gen-maxcut-reg4-160_s1.mc": "0.69", "gen-random_support-80_s3": "0.84", "gen-maxcut-sbm-140_s1.mc": "0.88",
        "gen-gnp-d16-90_s2": "1.00", "pm1s_100.9": "1.01", "max_cut_60_420_6.asc": "1.01", "pm1s_100.1": "about 1",
        "max_cut_60_500_6.asc": "1.12"}
WINDOWS = (1000, 5000, 20000)
LONG = 1000


def pct(mask, sub):
    k = int(sub.sum())
    return f"{100 * (mask & sub).sum() / k:.1f}" if k else "-"


def trails():
    """(label, gain, kept-broken mask, any-broken mask, upper bounds, variables set) per trail."""
    for path, ts in U.instances():
        inst = D.REPO / path
        n, cons = T.constraints(inst)
        nsoft = len([1 for _ in open(inst) if _.strip() and not _.startswith(("c", "p", "h"))])
        sizes = [U.form_size(c) for c in cons]
        keep, _ = U.kept(cons, sizes, nsoft)
        name = Path(path).name.replace(".wcnf", "")
        for t in ts:
            _, ubs, _, vals = T.read_trail(t, n)
            B = U.broken_matrix(vals, cons)
            label = f"`{t.name.replace('.trail', '')}` ({len(keep)} of {len(cons)} kept)"
            yield label, GAIN.get(name, "?"), B[:, keep].any(axis=1), B.any(axis=1), ubs, (vals != 0).sum(axis=1)


def main(argv):
    rows = list(trails())
    print("Table 1. Share of MaxCDCL's conflicts that break a kept constraint / any constraint, in %")
    print("| trail | gain | conflicts | " + " | ".join(f"first {w:,}" for w in WINDOWS)
          + " | opening | until the optimum | after the optimum | whole run |")
    print("|---|---:|---:|" + "---:|" * (len(WINDOWS) + 4))
    for label, gain, kb, eb, ubs, _ in rows:
        m = len(ubs)
        i = np.arange(m)
        parts = [i < w if w < m else None for w in WINDOWS] + list(T.phases(ubs)) + [i >= 0]
        cells = ["(shorter run)" if p is None else f"{pct(kb, p)} / {pct(eb, p)}" for p in parts]
        print(f"| {label} | {gain} | {m:,} | " + " | ".join(cells) + " |")
    print(f"\nTable 2. Under each upper bound held for at least {LONG:,} conflicts: share breaking a kept constraint, in %, "
          "and the median number of variables set at a conflict")
    print("| trail | gain | upper bound (conflicts): share at variables set |")
    print("|---|---:|---|")
    for label, gain, kb, _, ubs, setc in rows:
        op, _, _ = T.phases(ubs)
        m = len(ubs)
        i = int(np.argmax(~op)) if (~op).any() else m
        cells = []
        while i < m:
            j = i
            while j < m and ubs[j] == ubs[i]:
                j += 1
            if j - i >= LONG:
                cells.append(f"{ubs[i]} ({j - i:,}): {100 * kb[i:j].mean():.1f} at {int(np.median(setc[i:j]))}")
            i = j
        print(f"| {label} | {gain} | " + "; ".join(cells) + " |")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
