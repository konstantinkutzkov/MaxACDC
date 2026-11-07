#!/usr/bin/env python3
"""C04, step 3: recompute the constraints of the fork's -acdc-fixed independently.

  python3 tools/analysis/c04_recompute.py [--max2sat] [--count N] [--seed S] [FILE ...]

For each instance, the fork runs with -acdc-fixed -acdc-dump and prints at the
start the literals fixed at level 0 and, for every variable, its constraint or
why it has none. This script recomputes both from the instance file, reduced
by those level-0 literals (satisfied clauses removed, false literals removed,
repeated literals merged, tautologies dropped):
- a variable fixed at level 0 gets no constraint, and neither does a variable
  in a hard clause or in a soft clause of three or more literals;
- otherwise C(l) for the fork's preferred literal l: the term -u for each
  soft (l v u) and w for each soft (-l v w), with weights, complementary terms
  cancelled, and the bound d(-l) - d1(l) - 1, lowered by 1 per cancelled pair.
The fork reduces the clauses by the level-0 literals itself; its constraint is
reduced once more (a true term lowers the bound by its weight, a false term
drops out), which changes nothing unless the fork left a fixed literal in. The
preferred literal must follow the sign of the effective gap
g_v = d2(v) - d2(-v) + 2 (d1(v) - d1(-v)) in the reduced instance.

The kinds of result per variable:
- same: as recomputed;
- conservative: the fork gives no constraint where the rule allows one;
- WRONG-LESS-CONSERVATIVE: the fork gives a constraint the rule does not allow;
- WRONG-CONSTRAINT: the reduced constraint differs from the recomputed one;
- WRONG-ORIENTATION: the preferred literal does not follow the gap;
- WRONG-BLOCKED: the fork gives the variable a constraint, but flipping it can
  turn an assignment that satisfies the hard clauses into one that does not.
  This is the property soundness needs; it is tested exactly, over all
  assignments, on instances with hard clauses and at most 20 variables;
- hard-redundant: the variable is in a hard clause, but its flip never breaks
  one, as the exact test shows: MaxCDCL had dropped the clause as redundant;
- missing: a variable of the file that the fork never created;
- gone: the variable, or a term of its constraint, was eliminated or
  substituted by MaxCDCL before the constraints were built, so the fork never
  checks that constraint.
MaxCDCL may eliminate variables before the constraints are built and replace
their hard clauses by resolvents. The fork prints these variables, and this
script drops the hard clauses that contain them; without the resolvents, the
rule here is only less strict than the fork's view.
Without FILEs, the instances are drawn as the harness draws them
(--max2sat, --count, --seed). Exit code 1 if a WRONG kind occurs.
"""

from __future__ import annotations

import argparse
import random
import signal
import subprocess
import sys
import tempfile
from collections import Counter, defaultdict
from pathlib import Path

SOLVER = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(SOLVER / "tools"))

import fuzz  # noqa: E402
from wcnf import read  # noqa: E402

FORK = SOLVER / "maxacdc" / "code" / "simp" / "maxacdc"


def run_fork(path: Path, timeout: float) -> list[str]:
    """The fork's dump lines; the run is stopped after the timeout, since the
    dump comes at the start."""
    p = subprocess.Popen([str(FORK), "-acdc-fixed", "-acdc-dump", str(path)],
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    try:
        out, _ = p.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        p.send_signal(signal.SIGTERM)
        try:
            out, _ = p.communicate(timeout=5)
        except subprocess.TimeoutExpired:
            p.kill()
            out, _ = p.communicate()
    return [l for l in out.splitlines() if l.startswith("c acdc-dump ")]


def parse_dump(lines: list[str]):
    level0, gone, result = set(), set(), {}
    for line in lines:
        f = line.split()[2:]
        if f[0] == "level0":
            level0 = {int(x) for x in f[1:-1]}
        elif f[0] == "gone":
            gone = {int(x) for x in f[1:-1]}
        elif f[0] == "var":
            v, status = int(f[1]), f[2]
            if status in ("hard", "long", "fixed"):
                result[v] = (status, None, None, None)
            else:  # var V STATUS pref P bound B terms l:w ... 0
                terms = Counter()
                for t in f[8:-1]:
                    lit, w = t.split(":")
                    terms[int(lit)] += int(w)
                result[v] = (status, int(f[4]), int(f[6]), terms)
    return level0, gone, result


def normalize(clauses, sigma):
    """The clauses reduced by the level-0 literals sigma, as sets."""
    out = []
    for lits in clauses:
        s = set(lits)
        if s & sigma:
            continue
        s = {l for l in s if -l not in sigma}
        if any(-l in s for l in s):
            continue
        out.append(s)
    return out


def cancel(terms: Counter, bound: int) -> tuple[Counter, int]:
    terms = Counter({l: w for l, w in terms.items() if w > 0})
    for lit in list(terms):
        m = min(terms[lit], terms[-lit])
        if lit > 0 and m:
            terms[lit] -= m
            terms[-lit] -= m
            bound -= m
    return Counter({l: w for l, w in terms.items() if w > 0}), bound


def reduce_constraint(terms: Counter, bound: int, sigma: set[int]) -> tuple[Counter, int]:
    out = Counter()
    for lit, w in terms.items():
        if lit in sigma:
            bound -= w
        elif -lit not in sigma:
            out[lit] += w
    return cancel(out, bound)


class Formula:
    def __init__(self, soft: list[set[int]]):
        self.d1, self.d2, self.nb = Counter(), Counter(), defaultdict(list)
        for c in soft:
            if len(c) == 1:
                (x,) = c
                self.d1[x] += 1
            elif len(c) == 2:
                x, y = c
                self.d2[x] += 1
                self.d2[y] += 1
                self.nb[x].append(y)
                self.nb[y].append(x)

    def gap_pref(self, v: int) -> int:
        g = self.d2[v] - self.d2[-v] + 2 * (self.d1[v] - self.d1[-v])
        return v if g >= 0 else -v

    def constraint(self, pref: int) -> tuple[Counter, int]:
        terms = Counter()
        for u in self.nb[pref]:
            terms[-u] += 1
        for u in self.nb[-pref]:
            terms[u] += 1
        bound = self.d1[-pref] + self.d2[-pref] - self.d1[pref] - 1
        return cancel(terms, bound)


class FlipTest:
    """Whether flipping a variable can leave the feasible set: the assignments
    that satisfy the hard clauses, with the gone variables free (MaxCDCL sets
    them after the search). Exact, over all 2^n assignments as bit masks, for
    up to MAX_VARS variables."""

    MAX_VARS = 20

    def __init__(self, n: int, hard: list[tuple[int, ...]], gone: set[int]):
        self.n, self.size = n, 1 << n
        self.all = (1 << self.size) - 1
        self.masks = [self._mask(i) for i in range(n)]  # assignments with variable i + 1 true
        feasible = self.all
        for lits in hard:
            sat = 0
            for lit in lits:
                m = self.masks[abs(lit) - 1]
                sat |= m if lit > 0 else self.all & ~m
            feasible &= sat
        for g in gone:
            if g <= n:
                feasible |= self.flip(feasible, g)
        self.feasible = feasible

    def _mask(self, i: int) -> int:
        block, period = ((1 << (1 << i)) - 1) << (1 << i), 1 << (i + 1)
        return block * (self.all // ((1 << period) - 1))

    def flip(self, s: int, v: int) -> int:
        m, k = self.masks[v - 1], 1 << (v - 1)
        return ((s & m) >> k) | ((s & self.all & ~m) << k)

    def blocked(self, v: int) -> bool:
        return self.feasible & ~self.flip(self.feasible, v) & self.all != 0


def check(inst, dump_lines) -> list[tuple[str, int, str]]:
    sigma, gone, fork = parse_dump(dump_lines)
    soft_given = [lits for _, lits in inst.soft]
    soft_red = normalize(soft_given, sigma)
    # A hard clause with a variable that MaxCDCL eliminated before the fork
    # built its constraints was replaced by resolvents, which this script does
    # not compute; dropping it makes the rule only less strict.
    hard_red = [c for c in normalize(inst.hard, sigma) if not any(abs(l) in gone for l in c)]
    red = Formula(soft_red)
    rule = {}
    for c in hard_red:
        for l in c:
            rule.setdefault(abs(l), "hard")
    for c in soft_red:
        if len(c) > 2:
            for l in c:
                rule.setdefault(abs(l), "long")
    for l in sigma:
        rule.setdefault(abs(l), "fixed")
    n = max([inst.num_vars] + list(fork))
    # The search runs under the level-0 literals, so they count as hard units.
    flips = (FlipTest(n, list(inst.hard) + [(l,) for l in sigma], gone)
             if inst.hard and n <= FlipTest.MAX_VARS else None)
    out = []
    for v in range(1, n + 1):
        if v not in fork:  # a variable the fork never created
            out.append(("missing", v, "no dump line"))
            continue
        status, pref, bound, terms = fork[v]
        if v in gone or (terms and any(abs(l) in gone for l in terms)):
            out.append(("gone", v, f"fork {status}, never checked"))  # pcGone skips it
            continue
        if status in ("hard", "long", "fixed"):
            kind = "same" if rule.get(v) else "conservative"
            out.append((kind, v, f"fork {status}, rule {rule.get(v, 'eligible')}"))
            continue
        if flips is not None and flips.blocked(v):
            out.append(("WRONG-BLOCKED", v, f"fork {status}, but a flip of {v} can break a hard clause"))
            continue
        if rule.get(v) == "hard" and flips is not None:
            # In a hard clause, but its flip is never blocked: the clause is
            # redundant (subsumed, say), and MaxCDCL had dropped it.
            out.append(("hard-redundant", v, f"fork {status}"))
        elif rule.get(v):
            out.append(("WRONG-LESS-CONSERVATIVE", v, f"fork {status}, rule {rule[v]}"))
            continue
        if pref != red.gap_pref(v):
            out.append(("WRONG-ORIENTATION", v, f"fork pref {pref}, gap says {red.gap_pref(v)}"))
            continue
        got = reduce_constraint(terms, bound, sigma)
        want = red.constraint(pref)
        if got != want:
            out.append(("WRONG-CONSTRAINT", v, f"fork {status} {dict(got[0])} <= {got[1]}, "
                                                f"recomputed {dict(want[0])} <= {want[1]}"))
        elif rule.get(v) != "hard":
            out.append(("same", v, status))
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("files", nargs="*", type=Path)
    ap.add_argument("--max2sat", action="store_true")
    ap.add_argument("--count", type=int, default=200)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--max-vars", type=int, default=20)
    ap.add_argument("--timeout", type=float, default=3.0, help="seconds per fork run")
    args = ap.parse_args()
    kinds, wrong, instances, constraints = Counter(), [], 0, 0
    with tempfile.TemporaryDirectory() as tmp:
        if args.files:
            items = [(str(p), p) for p in args.files]
        else:
            items = []
            for i in range(args.count):
                rng = random.Random(args.seed * 1000003 + i)
                inst = fuzz.random_instance(rng, args.max_vars, True, args.max2sat)
                path = Path(tmp) / f"i{i}.wcnf"
                path.write_text(fuzz.instance_text(inst))
                items.append((f"seed {args.seed} instance {i}", path))
        for name, path in items:
            inst = read(str(path))
            results = check(inst, run_fork(path, args.timeout))
            instances += 1
            for kind, v, detail in results:
                kinds[kind] += 1
                constraints += detail.startswith(("constraint", "fork constraint"))
                if kind.startswith("WRONG"):
                    wrong.append(f"{kind} {name} var {v}: {detail}")
    print(f"{instances} instances, {sum(kinds.values())} variables, {constraints} constraints compared")
    for kind, count in sorted(kinds.items()):
        print(f"  {kind}: {count}")
    for line in wrong[:20]:
        print(line)
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
