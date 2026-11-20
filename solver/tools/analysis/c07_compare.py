#!/usr/bin/env python3
"""C07, step 2: the weighted encoder with unit weights against MaxACDC's own constraints.

    python3 -I tools/analysis/c07_compare.py [--count 400] [--seed 1] [--max-vars 30] [--binary PATH]

The user, 20 Nov: "Yes, build the encoder and its checks" (notes/c07_design.md, section 6). For random unweighted
formulas (tools/fuzz.py's draws: half partial Max-k-SAT with hard clauses, half Max 2-SAT), MaxACDC prints its last
round's reduced formula and every constraint it built with -acdc-encode-dump. It runs with both kinds, the delay
gate and its default order, with budgets too large to drop anything, so that the two size estimates (MaxACDC's smallest form against the
plain form written here) cannot matter. The weighted encoder (tools/acdcw.py, unit weights, --delay-like-maxacdc)
takes the dumped formula and must:
  - take one round without fixing anything (the dump is MaxACDC's last round);
  - find, for every variable and both kinds, the same kind (counting; preference, its one clause; void by count;
    void by the exactly-one pattern), the same literal and the same bound;
  - drop as many constraints by the delay gate, and keep as many.
Variables that MaxACDC's preprocessing eliminated (gone) get no constraint on either side.
Prints the counts compared and every difference; exits with 1 on a difference.
"""

from __future__ import annotations

import argparse
import json
import random
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))
import acdcw as A  # noqa: E402
from c18_encode_test import parse_dump  # noqa: E402
from fuzz import instance_text, random_instance  # noqa: E402

SOLVER = HERE.parents[1]
BINARY = SOLVER / "results" / "raw" / "c35_hour" / "maxacdc"  # MaxACDC's default binary, 40a3860d429f
# MaxACDC's default, with budgets so large that nothing is dropped for size (the orders need a budget)
FLAGS = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=1000000", "-acdc-order-delay", "-acdc-order-degree=-1",
         "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=1000000", "-acdc-encode-dump"]
KIND = {"counting": "counting", "one_clause": "preference", "void_count": "void_count", "void_alo": "void_alo"}


def compare(text: str, binary: Path, tmp: Path) -> tuple[str, Counter, list[str]]:
    path = tmp / "inst.wcnf"
    path.write_text(text)
    out = subprocess.run([str(binary)] + FLAGS + [str(path)], capture_output=True, text=True, timeout=60).stdout
    d = parse_dump(out)
    stats_lines = [line for line in out.splitlines() if line.startswith("c acdc-encode {")]
    stats = json.loads(stats_lines[-1][len("c acdc-encode "):]) if stats_lines else {}
    if d["vars"] is None:
        return "no dump", Counter(), []
    gone = {v for part in ("var", "ns") for v, (k, _, _) in d[part].items() if k == "gone"}
    n = d["vars"]
    hard = [tuple(c) for c in d["hard"]] + [(x,) for x in d["level0"]]
    soft = [(1, tuple(c)) for c in d["soft"]]
    a = A.analyze(n, hard, soft, nonstrict=True, skip=frozenset(gone))
    diffs: list[str] = []
    if a.conflict or a.rounds != 1 or a.units:
        return "compared", Counter(), [f"the dumped formula takes {a.rounds} rounds and fixes {a.units}"]
    counts = Counter()
    mine = {(c.var, c.strict): c for c in a.cons}
    for strict, theirs in ((True, d["var"]), (False, d["ns"])):
        for v, (kind, pref, bound) in theirs.items():
            if kind == "gone":
                counts["gone"] += 1
                continue
            c = mine.get((v, strict))
            label = f"variable {v} {'strict' if strict else 'non-strict'}"
            if c is None:
                diffs.append(f"{label}: MaxACDC has {kind}, the encoder none")
                continue
            counts["constraints"] += 1
            counts[kind] += 1
            if KIND.get(c.kind) != kind:
                diffs.append(f"{label}: MaxACDC {kind}, the encoder {c.kind}")
            elif pref is not None and (pref != c.lit or bound != c.bound):
                diffs.append(f"{label}: MaxACDC literal {pref} bound {bound}, the encoder {c.lit} {c.bound}")
        extra = [c for (v, s), c in mine.items() if s == strict and v not in theirs]
        diffs += [f"variable {c.var}: the encoder has {c.kind}, MaxACDC nothing" for c in extra]
    o = A.parser().parse_args(["-", "--budget", "0", "--nonstrict-budget", "0", "--delay-like-maxacdc"])
    kept, sel = A.select(a.cons, a.hard, a.soft, o)
    for key, theirs_key in (("gate_dropped", "gate_dropped"), ("ns_gate_dropped", "ns_gate_dropped")):
        if sel.get(key, 0) != stats.get(theirs_key, 0):
            diffs.append(f"{key}: MaxACDC {stats.get(theirs_key, 0)}, the encoder {sel.get(key, 0)}")
    for strict, theirs_key in ((True, "budget_kept"), (False, "ns_kept")):
        k = sum(1 for c in kept if c.strict == strict)
        if theirs_key in stats and k != stats[theirs_key]:
            diffs.append(f"kept ({'strict' if strict else 'non-strict'}): MaxACDC {stats[theirs_key]}, the encoder {k}")
    counts["gate_dropped"] += sel.get("gate_dropped", 0) + sel.get("ns_gate_dropped", 0)
    counts["kept"] += len(kept)
    return "compared", counts, diffs


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--count", type=int, default=400)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--max-vars", type=int, default=30)
    ap.add_argument("--binary", type=Path, default=BINARY)
    a = ap.parse_args(argv[1:])
    outcome, total, ndiff = Counter(), Counter(), 0
    with tempfile.TemporaryDirectory() as tmp:
        for i in range(a.count):
            rng = random.Random(a.seed * 1000003 + i)
            inst = random_instance(rng, a.max_vars, unweighted=True, max2sat=i % 2 == 1)
            status, counts, diffs = compare(instance_text(inst), a.binary, Path(tmp))
            outcome[status] += 1
            total += counts
            for line in diffs[:5]:
                print(f"instance {i} ({'Max 2-SAT' if i % 2 else 'partial'}): {line}")
            ndiff += len(diffs)
    print(f"{a.count} formulas: {dict(outcome)}")
    print(f"constraints compared {total['constraints']} ({', '.join(f'{k} {total[k]}' for k in KIND.values())}); "
          f"dropped by the delay gate {total['gate_dropped']}, kept {total['kept']}; variables gone {total['gone']}; "
          f"differences {ndiff}")
    return 1 if ndiff else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
