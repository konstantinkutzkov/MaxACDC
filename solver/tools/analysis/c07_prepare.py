#!/usr/bin/env python3
"""C07, step 2: Biq Mac's Ising set written for the weighted screen, with and without the constraints; no runs.

    python3 -I tools/analysis/c07_prepare.py [--out data/converted/c07/ising]

The user, 20 Nov: "Yes, build the encoder and its checks" (notes/c07_design.md, sections 6 and 7). For each of the
48 Max-Cut files in data/biqmac/all/mac/ising, writes <name>.wcnf (the formula alone: tools/acdcw.py --none) and
<name>.acdcw.wcnf (with MaxACDC's default constraints, tools/acdcw.py's defaults) under --out, which git ignores.

The check: on these formulas (no hard clauses, so no gate, and the budgets do not bind) the encoder must write, per
file, exactly the clauses that tools/analysis/c07_sizes.py counts from the graph: for every vertex, the minimal
violating sets of its two constraints over its 12 heaviest terms. Also prints, per group, the written clauses
against the soft clauses, the share of constraints by delay, and the encoder's time. Exits with 1 on a difference.
"""

from __future__ import annotations

import argparse
import collections
import re
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))
import acdcw as A  # noqa: E402
import c07_sizes as S  # noqa: E402

REPO = HERE.parents[2]
ISING = REPO / "data" / "biqmac" / "all" / "mac" / "ising"


def expected_clauses(path: Path) -> int:
    lines = path.read_text().split("\n")
    n, m = map(int, lines[0].split())
    adj = collections.defaultdict(list)
    for ln in lines[1:1 + m]:
        u, v, w = map(int, ln.split())
        if u != v and w != 0:
            adj[u].append(abs(w))
            adj[v].append(abs(w))
    total = 0
    for v in range(1, n + 1):
        ws = sorted(adj[v], reverse=True)
        tot = sum(ws)
        for b in (-(-tot // 2) - 1, tot // 2):
            total += len(S.minimal_sets(ws[:S.MAXD], b))
    return total


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out", type=Path, default=REPO / "data" / "converted" / "c07" / "ising")
    a = ap.parse_args(argv[1:])
    a.out.mkdir(parents=True, exist_ok=True)
    groups = collections.defaultdict(lambda: collections.Counter())
    diffs = 0
    for path in sorted(ISING.iterdir()):
        inst = A.read_input(str(path), "maxcut")
        base, _ = A.encode_text(inst, A.parser().parse_args([str(path), "--none"]),
                                (f"Biq Mac {path.name}, Max-Cut written by tools/acdcw.py --none",))
        (a.out / f"{path.name}.wcnf").write_text(base)
        t0 = time.process_time()
        text, stats = A.encode_text(inst, A.parser().parse_args([str(path)]),
                                    (f"Biq Mac {path.name}, Max-Cut with MaxACDC's default constraints, tools/acdcw.py",))
        dt = time.process_time() - t0
        (a.out / f"{path.name}.acdcw.wcnf").write_text(text)
        want = expected_clauses(path)
        if stats["clauses"] != want or stats.get("units") or stats.get("rounds") != 1:
            diffs += 1
            print(f"{path.name}: written {stats['clauses']} clauses, expected {want}; rounds {stats.get('rounds')}, "
                  f"units {stats.get('units')}")
        g = groups[re.sub(r"_\d+$", "", path.name)]
        g["files"] += 1
        g["clauses"] += stats["clauses"]
        g["soft"] += stats["soft"]
        g["kept"] += stats["kept"] + stats["ns_kept"]
        g["cut"] += stats.get("cut_terms", 0)
        g["dropped"] += stats.get("budget_dropped", 0) + stats.get("ns_budget_dropped", 0)
        for d, k in stats["kept_delay"].items():
            g["delay " + d] += k
        g["ms"] += round(1000 * dt)
    print("| group | files | written clauses / soft clauses | constraints kept | cut to 12 terms | delay 1 / 2 / 3+ | "
          "encoder time per file |")
    print("|---|---:|---:|---:|---:|---|---:|")
    for name, g in groups.items():
        d1, d2 = g["delay 1"], g["delay 2"]
        d3 = g["kept"] - d1 - d2
        print(f"| `{name}` | {g['files']} | {g['clauses'] / g['soft']:.2f} | {g['kept']} | {g['cut']} | "
              f"{100 * d1 / g['kept']:.0f}% / {100 * d2 / g['kept']:.0f}% / {100 * d3 / g['kept']:.0f}% | "
              f"{g['ms'] / g['files'] / 1000:.2f} s |")
    print(f"budget drops: {sum(g['dropped'] for g in groups.values())}; files with a difference: {diffs}")
    return 1 if diffs else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
