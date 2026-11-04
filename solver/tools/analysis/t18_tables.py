#!/usr/bin/env python3
"""The tables of the T18 section in notes/results.md. Run in solver/:

  python3 tools/analysis/t18_tables.py results/t18_stage1.csv results/t18_stage2.csv
"""
import csv
import math
import re
import statistics as st
import sys
from collections import defaultdict

sys.path.insert(0, __file__.rsplit("/", 1)[0])
from t18_significance import analyse  # noqa: E402

SOLVED = ("OPTIMUM FOUND", "UNSATISFIABLE")
TERMINAL = ("prunes_hard", "prunes_constraint", "prunes_sum", "prunes_ub", "prunes_subsets", "improvements")


def load(path):
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def solved(r):
    return r["status"] in SOLVED


def grouped(rows):
    by = defaultdict(dict)
    for r in rows:
        by[r["set"], r["instance"]][r["config"]] = r
    sets = list(dict.fromkeys(r["set"] for r in rows))
    return sets, {s: [c for (k, _), c in by.items() if k == s] for s in sets}


def fmt_p(p):
    return f"{p:.0e}" if p < 0.001 else f"{p:.3f}" if p < 0.01 else f"{p:.2f}"


def factor(logs):
    if not logs:
        return "–"
    x = 10 ** st.median(logs)
    if x >= 1000:
        return re.sub(r"e\+0*", "e", f"{x:.1e}")
    return f"{x:.0f}" if x >= 10 else f"{x:.2g}"


def par2(c, x, timeout):
    return float(c[x]["wall_time"]) if solved(c[x]) else 2 * timeout


def stage1_table(rows):
    sets, groups = grouped(rows)
    timeout = float(rows[0]["timeout"])
    print("| set | instances | clauses / n | solved, failed / full | PAR-2 s, failed / full | "
          "C(v) share of the leaves | full better / worse | p |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|")
    for s in sets + ["all"]:
        inst = groups[s] if s != "all" else [c for g in groups.values() for c in g]
        dens = st.median(int(c["failed-full"]["clauses"]) / int(c["failed-full"]["vars"]) for c in inst)
        share = st.median(int(c["failed-full"]["prunes_constraint"]) /
                          max(1, sum(int(c["failed-full"][k]) for k in TERMINAL)) for c in inst)
        a = analyse(inst)
        sa = sum(solved(c["failed"]) for c in inst)
        sb = sum(solved(c["failed-full"]) for c in inst)
        pa = sum(par2(c, "failed", timeout) for c in inst)
        pb = sum(par2(c, "failed-full", timeout) for c in inst)
        dens_cell = f"{dens:.1f}" if s != "all" else ""
        print(f"| {s} | {len(inst)} | {dens_cell} | {sa} / {sb} | {pa:,.0f} / {pb:,.0f} | {share:.1%} | "
              f"{a['wins']} / {a['losses']} | {fmt_p(a['p_all'])} |")


def open_table(rows, a, b, sets_filter=None):
    sets, groups = grouped(rows)
    print(f"| set | open in both | {b} closed more / less | median factor | {b} cost better / worse |")
    print("|---|---:|---:|---:|---:|")
    for s in sets:
        pairs = [c for c in groups[s] if a in c and b in c and not solved(c[a]) and not solved(c[b])]
        if not pairs:
            continue
        pa = [float(c[a]["progress"]) for c in pairs]
        pb = [float(c[b]["progress"]) for c in pairs]
        more = sum(y > x for x, y in zip(pa, pb))
        less = sum(y < x for x, y in zip(pa, pb))
        logs = [math.log10(y / x) for x, y in zip(pa, pb) if x > 0 and y > 0]
        costs = [(int(c[a]["cost"]), int(c[b]["cost"])) for c in pairs if c[a]["cost"] and c[b]["cost"]]
        print(f"| {s} | {len(pairs)} | {more} / {less} | {factor(logs)} | "
              f"{sum(y < x for x, y in costs)} / {sum(y > x for x, y in costs)} |")


def config_table(rows):
    configs = list(dict.fromkeys(r["config"] for r in rows))
    timeout = float(rows[0]["timeout"])
    print("| configuration | solved of 216 | PAR-2 s |")
    print("|---|---:|---:|")
    for x in configs:
        mine = [r for r in rows if r["config"] == x]
        p = sum(float(r["wall_time"]) if solved(r) else 2 * timeout for r in mine)
        print(f"| {x} | {sum(map(solved, mine))} | {p:,.0f} |")


def ladder_table(rows, configs):
    sets, groups = grouped(rows)
    timeout = float(rows[0]["timeout"])
    print(f"| set | solved | PAR-2 s | common | nodes on the common instances | search s on the common instances |")
    print("|---|---:|---:|---:|---:|---:|")
    for s in sets + ["all"]:
        inst = groups[s] if s != "all" else [c for g in groups.values() for c in g]
        common = [c for c in inst if all(solved(c[x]) for x in configs)]
        n_solved = [sum(solved(c[x]) for c in inst) for x in configs]
        p = [sum(par2(c, x, timeout) for c in inst) for x in configs]
        nodes = [sum(int(c[x]["nodes"]) for c in common) for x in configs]
        time = [sum(float(c[x]["time_search"]) for c in common) for x in configs]
        node_cell = " / ".join(f"{v:,}" for v in nodes) if common else "–"
        time_cell = " / ".join(f"{t:.1f}" for t in time) if common else "–"
        print(f"| {s} | {' / '.join(map(str, n_solved))} | {' / '.join(f'{v:,.0f}' for v in p)} | {len(common)} | "
              f"{node_cell} | {time_cell} |")


def units_table(rows):
    sets, groups = grouped(rows)
    configs = ["units", "units-cv", "units-prop", "units-full"]
    print("| set | solved, units / -cv / -prop / -full | open in both: units-full closed more / less | "
          "median factor | the sum check: -full ÷ -prop, median factor |")
    print("|---|---:|---:|---:|---:|")
    for s in sets:
        inst = groups[s]
        n_solved = [sum(solved(c[x]) for c in inst) for x in configs]
        pairs = [c for c in inst if not solved(c["units"]) and not solved(c["units-full"])]
        pa = [float(c["units"]["progress"]) for c in pairs]
        pb = [float(c["units-full"]["progress"]) for c in pairs]
        more = sum(y > x for x, y in zip(pa, pb))
        less = sum(y < x for x, y in zip(pa, pb))
        logs = [math.log10(y / x) for x, y in zip(pa, pb) if x > 0 and y > 0]
        sums = [math.log10(float(c["units-full"]["progress"]) / float(c["units-prop"]["progress"]))
                for c in inst if not solved(c["units-prop"]) and not solved(c["units-full"])
                and float(c["units-prop"]["progress"]) > 0 and float(c["units-full"]["progress"]) > 0]
        print(f"| {s} | {' / '.join(map(str, n_solved))} | {more} / {less} | {factor(logs)} | {factor(sums)} |")


def ub_strength_table(rows):
    """How often the constraints act under unit cancellation and under failed literals (medians)."""
    sets, groups = grouped(rows)
    configs = ("units-full", "failed-full")

    def leaves(r, key):
        return int(r[key]) / max(1, sum(int(r[k]) for k in TERMINAL))

    def per_cv(r, key):
        return int(r[key]) / max(1, int(r["constraints"]))

    print("| set | instances | C(v) share of the leaves, units-full / failed-full | sum check share of the leaves | "
          "prunes per C(v) | forced literals per C(v) |")
    print("|---|---:|---:|---:|---:|---:|")
    for s in sets:
        inst = groups[s]

        def cell(f, key, fmt):
            return " / ".join(format(st.median(f(c[x], key) for c in inst), fmt) for x in configs)

        print(f"| {s} | {len(inst)} | {cell(leaves, 'prunes_constraint', '.1%')} | "
              f"{cell(leaves, 'prunes_sum', '.1%')} | {cell(per_cv, 'prunes_constraint', '.2f')} | "
              f"{cell(per_cv, 'forced_constraint', '.2f')} |")


def ub_time_table(rows):
    """Search time per node and the share spent in the UB, failed vs failed-full."""
    sets, groups = grouped(rows)
    print("| set | ms per node, failed / full | UB ms per node, failed / full |")
    print("|---|---:|---:|")
    for s in sets:
        def ms(x, key):
            vals = [1000 * float(c[x][key]) / int(c[x]["nodes"]) for c in groups[s] if int(c[x]["nodes"]) > 100]
            return st.median(vals) if vals else float("nan")
        print(f"| {s} | {ms('failed', 'time_search'):.2f} / {ms('failed-full', 'time_search'):.2f} | "
              f"{ms('failed', 'time_ub'):.2f} / {ms('failed-full', 'time_ub'):.2f} |")


def activity_table(rows):
    """How often C(v) acts in failed-full: prunes and forced literals per constraint (medians)."""
    sets, groups = grouped(rows)
    print("| set | prunes per C(v) | forced literals per C(v) |")
    print("|---|---:|---:|")
    for s in sets:
        runs = [c["failed-full"] for c in groups[s] if int(c["failed-full"]["constraints"]) > 0]
        prunes = st.median(int(r["prunes_constraint"]) / int(r["constraints"]) for r in runs)
        forced = st.median(int(r["forced_constraint"]) / int(r["constraints"]) for r in runs)
        print(f"| {s} | {prunes:.2f} | {forced:.2f} |")


def main():
    s1, s2 = load(sys.argv[1]), load(sys.argv[2])
    print("## stage 1\n")
    stage1_table(s1)
    print("\n## stage 1, open in both\n")
    open_table(s1, "failed", "failed-full")
    print("\n## stage 2, configurations\n")
    config_table(s2)
    print("\n## stage 2, UB modes\n")
    ladder_table(s2, ["units", "subsets", "failed"])
    print("\n## stage 2, failed ladder\n")
    ladder_table(s2, ["failed", "failed-cv", "failed-prop", "failed-full"])
    print("\n## stage 2, units ladder\n")
    units_table(s2)
    print("\n## stage 2, the constraints under each UB\n")
    ub_strength_table(s2)
    print("\n## stage 1, time per node\n")
    ub_time_table(s1)
    print("\n## stage 1, C(v) activity\n")
    activity_table(s1)


if __name__ == "__main__":
    main()
