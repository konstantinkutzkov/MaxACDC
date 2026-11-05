#!/usr/bin/env python3
"""Hard and soft clauses in the MaxSAT Evaluation collection (README, Section 6).

  python3 -I mse_shares.py [DIR]

DIR holds meta.db and base.db, the metadata of the collection; the default is
mse/metadata. base.db gives the numbers of hard and soft clauses of each length,
meta.db the family and the tracks of each instance. Prints the table of
Section 6 and the families without hard clauses in the tracks since 2017.
"""

import os
import sqlite3
import statistics as st
import sys
from collections import Counter, defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))
D = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "mse", "metadata")
meta = sqlite3.connect(f"file:{D}/meta.db?mode=ro", uri=True)
base = sqlite3.connect(f"file:{D}/base.db?mode=ro", uri=True)


def num(x):
    try:
        return int(float(x))
    except (TypeError, ValueError):
        return None


family = dict(meta.execute("SELECT hash, family FROM features"))
used = defaultdict(set)
for h, v in meta.execute("SELECT hash, value FROM used_in"):
    used[h].add(v)

cols = ["h_clauses", "s_clauses", "variables"] + [f"s_cls{k}" for k in range(1, 10)] + ["s_cls10p"]
inst = {}
for row in base.execute(f"SELECT hash, {', '.join(cols)} FROM features"):
    r = {c: num(x) for c, x in zip(cols, row[1:])}
    if None in (r["h_clauses"], r["s_clauses"], r["variables"]):
        continue
    inst[row[0]] = r


# Tracks are named <year>-<kind>-<weights>, e.g. 2024-exact-weighted or 2016-pms-crafted.
def year(track):
    head = track.split("-")[0]
    return int(head) if head.isdigit() else None


def kind(track):
    parts = track.split("-")
    return parts[1] if len(parts) > 1 else ""


def select(pred):
    return [h for h, ts in used.items() if h in inst and any(pred(t) for t in ts)]


def report(label, hs):
    rows = [inst[h] for h in hs]
    hard = [r for r in rows if r["h_clauses"] > 0]
    soft = [r for r in rows if r["s_clauses"] > 0]
    all_units = sum(r["s_cls1"] == r["s_clauses"] for r in soft)
    hard_share = [r["h_clauses"] / (r["h_clauses"] + r["s_clauses"]) for r in rows if r["h_clauses"] + r["s_clauses"] > 0]
    # Lower bound on the share of variables in no soft clause: the soft clauses
    # have sum_k k*s_cls_k literal occurrences, so they contain at most that many variables.
    lb = [max(0.0, 1 - sum(k * r[f"s_cls{k}"] for k in range(1, 10)) / r["variables"])
          for r in hard if r["s_cls10p"] == 0 and r["variables"] > 0]
    print(f"| {label} | {len(rows):,} | {len(hard) / len(rows):.1%} | {st.median(hard_share):.1%} | "
          f"{all_units / len(soft):.1%} | {st.median(lb):.1%} |")


print("| Instances | Count | With hard clauses | Hard clauses among all clauses, median | "
      "All soft clauses are units | Variables in no soft clause, median lower bound |")
print("|---|---:|---:|---:|---:|---:|")
report("Tracks 2017–2026", select(lambda t: (year(t) or 0) >= 2017))
report("Tracks 2017–2026, exact or complete", select(lambda t: (year(t) or 0) >= 2017 and kind(t) in ("exact", "complete")))
for cat in ("industrial", "crafted", "random"):
    # The endswith test also catches the 2010–2015 tracks named wpms_random.
    report(f"2009–2016, {cat}", select(lambda t, c=cat: 2009 <= (year(t) or 0) <= 2016 and t.endswith(c)))
report("Whole collection", list(inst))

recent = select(lambda t: (year(t) or 0) >= 2017)
nohard = Counter(family.get(h, "?") for h in recent if inst[h]["h_clauses"] == 0)
print(f"\nTracks 2017–2026 without hard clauses: {sum(nohard.values())} instances in {len(nohard)} families")
print(", ".join(f"{f} ({c})" for f, c in nohard.most_common(20)))
