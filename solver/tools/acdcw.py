#!/usr/bin/env python3
"""C07, step 2: MaxACDC's constraints with weights, written into a weighted formula for any solver.

    python3 -I tools/acdcw.py INSTANCE [-o OUT] [--format auto|wcnf|cnf|maxcut] [options]

The user, 20 Nov: "Yes, build the encoder and its checks" (notes/c07_design.md, route A). The tool reads a weighted
formula (WCNF in either format, or a Max-Cut edge list with --format maxcut), builds the constraints of MaxACDC's
default with weights (notes/c07_design.md, section 2), and writes the formula again in the 2022 WCNF format, with
the constraints as hard clauses after it. Auxiliary variables, where needed, are numbered after the formula's
variables. A solver of weighted formulas (WMaxCDCL 2026) then runs on the file unchanged; tools/acdcw_solve.py does
both and cuts the auxiliary variables from the v line. --none writes the formula alone, the reference file.

The constraints of a variable v with preferred literal l (MaxACDC's orientation: l = v when the weight of v's soft
units, counted twice, and of its soft clauses of two or more literals is at least that of -v's, so that l has the
smaller bound; until 21 Nov the binary soft clauses only, --orient-short, C43):
    C(l), strict:       l  or an escape  or  the true terms weigh at most W(-l) - W1(l) - 1
    C'(v), non-strict:  -l or an escape  or  the true terms of C(-l) weigh at most W(l) - W1(-l)
W(x) is the weight of the soft clauses containing x, W1(x) that of the soft units (x). For a constraint of the
literal x, a soft clause (x v u) of weight w gives the term -u of weight w, a clause (-x v e) the term e; longer
soft clauses give a term over an auxiliary variable ([D = 0] for (x v D), [E = 1] for (-x v E)). Equal one-literal
terms merge, complementary ones cancel (their common weight leaves the bound). An escape is a hard clause (-x v R)
with all of R false: then flipping v would break it. As in MaxACDC (maxacdc/code/core/AcdcEncode.cc):
- the formula is reduced under unit propagation of its hard clauses;
- an escape whose R cannot be all false (unit propagation over the hard clauses refutes it) is left out, and a
  refuted binary escape (-x v r) fixes r;
- a constraint with a negative bound and no escape fixes its literal; fixed literals start a new round, until a
  round fixes none, and only the last round's constraints are written;
- void constraints are left out: no more term weight than the bound (void_count), or the exactly-one pattern
  (void_alo: a hard clause (x v q1 ... qk) whose every q is the complement of a binary escape);
- a constraint with a negative bound and escapes is one clause: x or an escape (MaxACDC's preference kind).

Selection, as MaxACDC's default (-acdc-max-delay=5 -acdc-budget=2 -acdc-order-delay -acdc-order-degree=-1
-acdc-gate-hard-only -acdc-nonstrict -acdc-nonstrict-budget=2):
- with hard clauses in the reduced formula, the constraints whose delay exceeds --max-delay are dropped;
- each kind then keeps, first fit, what fits in --budget (--nonstrict-budget) times the reduced formula's clauses,
  in the order: delay (if gated), mean degree of the constraint's literals in short hard clauses (lowest first),
  size, variable. A budget of 0 or less means no limit.
The delay is the fewest terms that must be true before the constraint acts, plus its escapes. --delay-like-maxacdc
uses MaxACDC's formula, floor(bound / gcd of the one-literal weights) + 1 plus the escapes, which equals it for
equal weights.

Form: the plain one. For each minimal set S of terms that weighs more than the bound, the clause of the literal x,
the escapes' literals and the negations of S's terms. An escape (-x v r) contributes -r; a longer one an auxiliary
literal that is true exactly when R is all false. A constraint with more than --max-terms terms, or more than
--max-sets minimal sets, keeps its heaviest terms with the same bound: weaker, still exact. MaxACDC's counter forms
(sequential counter, totalizer) are not written here, and the size in the budget is that of what is written.

Exact by notes/c07_design.md, section 2: adding any set of these constraints keeps the optimum.
"""

from __future__ import annotations

import argparse
import io
import json
import math
import sys
from collections import Counter, defaultdict
from dataclasses import dataclass, field
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE / "analysis"))
from c17_inventory import Prop, normalize, reduce_at  # noqa: E402
from wcnf import Instance, read, write_wcnf  # noqa: E402

KINDS = ("fixed", "one_clause", "counting", "void_count", "void_alo")


@dataclass
class Con:
    var: int
    lit: int  # the constraint holds when this literal is true
    strict: bool
    bound: int = 0
    lits: dict = field(default_factory=dict)  # one-literal terms: literal -> weight
    conj: list = field(default_factory=list)  # (weight, literals all true), the term [D = 0]
    disj: list = field(default_factory=list)  # (weight, literals one true), the term [E = 1]
    esc: list = field(default_factory=list)  # R of each escape (-lit v R)
    dead: int = 0  # escapes left out
    kind: str = ""
    delay: float = 0
    size: int = 0
    sets: list = field(default_factory=list)  # minimal violating sets, as tuples of indices into terms
    terms: list = field(default_factory=list)  # (weight, ref), heaviest first, after any cut
    cut: bool = False  # terms dropped (--max-terms or --max-sets)

    def total(self) -> int:
        return sum(self.lits.values()) + sum(w for w, _ in self.conj) + sum(w for w, _ in self.disj)

    def weights(self) -> list[int]:
        return sorted(list(self.lits.values()) + [w for w, _ in self.conj] + [w for w, _ in self.disj], reverse=True)


# ------------------------------------------------------------------------------------------------------- reading
def read_input(path: str, fmt: str = "auto") -> Instance:
    return read(path, fmt)


def clean(inst: Instance) -> tuple[list[tuple[int, ...]], list[tuple[int, tuple[int, ...]]], bool]:
    """The hard and soft clauses without tautologies and repeated literals, weight-0 soft clauses dropped; and
    whether a hard clause is empty."""
    hard, soft, empty = [], [], False
    for c in inst.hard:
        n = normalize(c)
        if n is None:
            continue
        if not n:
            empty = True
        hard.append(n)
    for w, c in inst.soft:
        n = normalize(c)
        if n is None or w <= 0:
            continue
        soft.append((w, n))
    return hard, soft, empty


def reduce_soft(soft, prop):
    """The soft clauses under the root assignment: satisfied ones dropped, false literals removed."""
    out = []
    for w, c in soft:
        if any(prop.value(x) == 1 for x in c):
            continue
        out.append((w, tuple(x for x in c if prop.value(x) == 0)))
    return out


# --------------------------------------------------------------------------------------------------- constraints
def build(v, lit, strict, soft, soft_occ, hard, hard_occ) -> Con:
    """The constraint of literal lit (C(lit) if strict, else the non-strict one with lit = -l): terms, bound,
    escapes. As tools/analysis/c17_inventory.py's build, with weights."""
    c = Con(var=v, lit=lit, strict=strict)
    c.esc = [tuple(x for x in hard[i] if x != -lit) for i in hard_occ.get(-lit, ())]
    w1_pos = w_neg = 0
    lits = defaultdict(int)
    for i in soft_occ.get(lit, ()):
        w, cl = soft[i]
        rest = [x for x in cl if x != lit]
        if not rest:
            w1_pos += w
        elif len(rest) == 1:
            lits[-rest[0]] += w  # [D = 0] for D = (u) is the literal -u
        else:
            c.conj.append((w, tuple(-x for x in rest)))  # [D = 0]: all of D false
    for i in soft_occ.get(-lit, ()):
        w, cl = soft[i]
        w_neg += w
        rest = [x for x in cl if x != -lit]
        if len(rest) == 1:
            lits[rest[0]] += w  # [E = 1] for E = (e) is the literal e
        elif len(rest) > 1:
            c.disj.append((w, tuple(rest)))  # [E = 1]: some literal of E true
    bound = w_neg - w1_pos - (1 if strict else 0)
    for x in list(lits):
        if x > 0 and -x in lits:
            m = min(lits[x], lits[-x])
            lits[x] -= m
            lits[-x] -= m
            bound -= m
    c.lits = {x: w for x, w in lits.items() if w > 0}
    c.bound = bound
    return c


def classify(c: Con, prop: Prop, hard, hard_occ, new_units: list[tuple[str, int]]) -> None:
    """MaxACDC's order: void by count; escapes refuted; fixed; void by the exactly-one pattern; one clause or
    counting."""
    if c.bound >= 0 and c.total() <= c.bound:
        c.kind = "void_count"
        return
    kept = []
    for r_lits in c.esc:
        pos = len(prop.trail)
        ok = all(prop.assign(-r) for r in r_lits) and prop.propagate()
        prop.backtrack(pos)
        if ok:
            kept.append(r_lits)
        else:
            c.dead += 1
            if len(r_lits) == 1:
                new_units.append(("esc", r_lits[0]))  # -r fails at the root, so r holds
    c.esc = kept
    if c.bound < 0 and not c.esc:
        c.kind = "fixed"
        new_units.append(("fixed", c.lit))
        return
    binary = {r[0] for r in c.esc if len(r) == 1}
    if binary:
        for i in hard_occ.get(c.lit, ()):
            q = [x for x in hard[i] if x != c.lit]
            if q and all(-x in binary for x in q):
                c.kind = "void_alo"
                return
    c.kind = "one_clause" if c.bound < 0 else "counting"


@dataclass
class Analysis:
    units: list  # literals fixed by the constraints and by refuted binary escapes, in order
    hard: list  # the last round's reduced formula
    soft: list
    cons: list
    rounds: int
    counts: Counter
    conflict: bool = False


def analyze(n, hard_in, soft_in, nonstrict=True, skip=frozenset(), orient_short=False) -> Analysis:
    """The rounds: build every constraint on the reduced formula, fix what they fix, repeat until nothing is fixed.
    The variables in skip get no constraint (for the comparison with MaxACDC: the ones its preprocessing eliminated)."""
    units: list[int] = []
    counts = Counter()
    rounds = 0
    while True:
        rounds += 1
        prop = Prop(n, hard_in + [(u,) for u in units])
        if prop.empty or not (all(prop.assign(u) for u in prop.root_units) and prop.propagate()):
            return Analysis(units, [], [], [], rounds, counts, conflict=True)
        hard = reduce_at(hard_in, prop)
        soft = [(w, c) for w, c in reduce_soft(soft_in, prop) if c]
        hard_occ, soft_occ = defaultdict(list), defaultdict(list)
        for i, h in enumerate(hard):
            for x in h:
                hard_occ[x].append(i)
        w1, w2 = defaultdict(int), defaultdict(int)
        for i, (w, c) in enumerate(soft):
            for x in c:
                soft_occ[x].append(i)
                if len(c) == 1:
                    w1[x] += w
                elif len(c) == 2 or not orient_short:  # C43: every soft clause of two or more literals
                    w2[x] += w
        cons, new_units = [], []
        for v in range(1, n + 1):
            if prop.val[v] != 0 or v in skip:
                continue
            g = w2[v] - w2[-v] + 2 * (w1[v] - w1[-v])
            pref = v if g >= 0 else -v
            todo = [(pref, True)] + ([(-pref, False)] if nonstrict else [])
            for lit, strict in todo:
                c = build(v, lit, strict, soft, soft_occ, hard, hard_occ)
                classify(c, prop, hard, hard_occ, new_units)
                cons.append(c)
        counts["units"] += sum(1 for why, _ in new_units if why == "fixed")
        counts["esc_units"] += sum(1 for why, _ in new_units if why == "esc")
        units_now = [u for u in dict.fromkeys(u for _, u in new_units) if prop.value(u) != 1]
        if not units_now:
            return Analysis(units, hard, soft, cons, rounds, counts)
        units += units_now


# ----------------------------------------------------------------------------------------------------- the form
def minimal_sets(ws: list[int], bound: int, limit: int) -> list[tuple[int, ...]] | None:
    """The minimal sets of indices whose weights sum to more than bound, for weights sorted heaviest first; None if
    there are more than limit. A set is found when its last (lightest) element takes it over the bound, so every
    set found is minimal and every minimal set is found."""
    n = len(ws)
    suffix = [0] * (n + 1)
    for i in range(n - 1, -1, -1):
        suffix[i] = suffix[i + 1] + ws[i]
    out: list[tuple[int, ...]] = []
    chosen: list[int] = []

    def rec(i: int, s: int) -> bool:
        for j in range(i, n):
            if s + suffix[j] <= bound:
                return True
            chosen.append(j)
            if s + ws[j] > bound:
                out.append(tuple(chosen))
                if len(out) > limit:
                    return False
            elif not rec(j + 1, s + ws[j]):
                return False
            chosen.pop()
        return True

    return out if rec(0, 0) else None


def terms_of(c: Con) -> list[tuple[int, tuple]]:
    ts = [(w, ("lit", x)) for x, w in sorted(c.lits.items(), key=lambda t: (abs(t[0]), t[0]))]
    ts += [(w, ("conj", t)) for w, t in c.conj] + [(w, ("disj", t)) for w, t in c.disj]
    return sorted(ts, key=lambda t: -t[0])


def esc_cost(r_lits) -> int:
    """Size (clauses plus auxiliary variables) of an escape's literal: none for a binary escape; else an auxiliary
    variable with |R| + 1 clauses."""
    return 0 if len(r_lits) == 1 else len(r_lits) + 2


def term_cost(ref) -> int:
    kind, x = ref
    return 0 if kind == "lit" else 2 if kind == "conj" else 1 + len(x)


def plan_form(c: Con, max_terms: int, max_sets: int) -> None:
    """The plain form's sets and size; the terms cut to the heaviest ones if needed."""
    esc = sum(esc_cost(r) for r in c.esc)
    if c.kind == "one_clause":
        c.size = 1 + esc
        return
    ts = terms_of(c)
    keep = min(len(ts), max_terms)
    while True:
        sets = minimal_sets([w for w, _ in ts[:keep]], c.bound, max_sets)
        if sets is not None:
            break
        keep -= 1
    c.cut = keep < len(ts)
    c.terms, c.sets = ts[:keep], sets
    used = {i for s in sets for i in s}
    c.size = len(sets) + esc + sum(term_cost(c.terms[i][1]) for i in used)


def delay_of(c: Con, like_maxacdc: bool) -> float:
    if c.bound < 0:
        return len(c.esc)
    if like_maxacdc:
        g = 1 if (c.conj or c.disj) else math.gcd(*c.lits.values()) if c.lits else 1
        return c.bound // g + 1 + len(c.esc)
    s = 0
    for k, w in enumerate(c.weights(), 1):
        s += w
        if s > c.bound:
            return k + len(c.esc)
    return math.inf


def select(cons: list[Con], hard, soft, opts) -> tuple[list[Con], Counter]:
    """The kept constraints in variable order, and the counts of the selection."""
    counts = Counter()
    live = [c for c in cons if c.kind in ("one_clause", "counting")]
    for c in live:
        c.delay = delay_of(c, opts.delay_like_maxacdc)
        plan_form(c, opts.max_terms, opts.max_sets)
        counts["cut_terms"] += c.cut
    selecting = opts.budget > 0 or opts.nonstrict_budget > 0 or opts.max_delay >= 0
    if not selecting:
        return live, counts
    gate = opts.max_delay >= 0 and (not opts.gate_hard_only or bool(hard))
    hdeg = defaultdict(float)
    for h in hard:
        if len(h) in (2, 3):
            for x in h:
                hdeg[x] += 1.0 / (len(h) - 1)
    size_formula = len(hard) + len(soft)
    kept = []
    for strict, budget in ((True, opts.budget), (False, opts.nonstrict_budget)):
        group = [c for c in live if c.strict == strict]
        if gate:
            dropped = [c for c in group if c.delay > opts.max_delay]
            counts[("" if strict else "ns_") + "gate_dropped"] += len(dropped)
            group = [c for c in group if c.delay <= opts.max_delay]

        def key(c):
            d = c.delay if (opts.order_delay and gate) else 0
            deg = 0.0
            if opts.order_degree:
                lits = [c.lit] + list(c.lits)
                deg = sum(hdeg[x] for x in lits) / len(lits) * 1000 * (1 if opts.order_degree < 0 else -1)
            return (d, deg, c.size, c.var)

        group.sort(key=key)
        cap = budget * size_formula if budget > 0 else math.inf
        used = 0
        for c in group:
            if used + c.size <= cap:
                used += c.size
                kept.append(c)
            else:
                counts[("" if strict else "ns_") + "budget_dropped"] += 1
    kept.sort(key=lambda c: (c.var, not c.strict))
    return kept, counts


class Writer:
    """Auxiliary variables, shared between constraints with the same term or escape."""

    def __init__(self, n: int):
        self.next = n + 1
        self.aux: dict = {}
        self.defs: list[tuple[int, ...]] = []

    def new(self) -> int:
        v = self.next
        self.next += 1
        return v

    def term(self, ref) -> int:
        kind, x = ref
        if kind == "lit":
            return x
        if ref not in self.aux:
            t = self.new()
            self.aux[ref] = t
            if kind == "conj":  # t if all of x hold: (t v D), with x the negations of D's literals
                self.defs.append((t,) + tuple(-y for y in x))
            else:  # t if some literal of x holds
                self.defs += [(-e, t) for e in x]
        return self.aux[ref]

    def escape(self, r_lits) -> int:
        if len(r_lits) == 1:
            return -r_lits[0]
        key = ("esc", r_lits)
        if key not in self.aux:
            g = self.new()
            self.aux[key] = g
            self.defs.append((g,) + tuple(r_lits))  # g if all of R is false
            self.defs += [(-g, -r) for r in r_lits]  # and only then
        return self.aux[key]

    def clauses(self, c: Con) -> list[tuple[int, ...]]:
        guard = (c.lit,) + tuple(self.escape(r) for r in c.esc)
        if c.kind == "one_clause":
            return [guard]
        return [guard + tuple(-self.term(c.terms[i][1]) for i in s) for s in c.sets]


# ------------------------------------------------------------------------------------------------------- encode
@dataclass
class Result:
    out: Instance  # the instance with the constraints
    stats: dict
    analysis: Analysis | None = None
    kept: list = field(default_factory=list)
    writer: Writer | None = None


def encode_detail(inst: Instance, opts) -> Result:
    """The instance with the constraints as hard clauses after its own clauses, the statistics, and (for the tests)
    the analysis, the kept constraints and the auxiliary variables."""
    n = inst.num_vars
    stats: dict = {"vars": n, "hard": len(inst.hard), "soft": len(inst.soft)}
    hard, soft, empty = clean(inst)
    if opts.none or empty:
        stats["skipped"] = "none" if opts.none else "empty hard clause"
        return Result(inst, stats)
    a = analyze(n, hard, soft, nonstrict=not opts.no_nonstrict, orient_short=getattr(opts, "orient_short", False))
    stats["rounds"] = a.rounds
    if a.conflict:
        stats["skipped"] = "the hard clauses conflict at the root"
        return Result(inst, stats, a)
    kept, sel = select(a.cons, a.hard, a.soft, opts)
    w = Writer(n)
    added = [(u,) for u in a.units]
    for c in kept:
        added += w.clauses(c)
    added += w.defs
    for kind in KINDS:
        stats[kind] = sum(1 for c in a.cons if c.kind == kind and c.strict)
        stats["ns_" + kind] = sum(1 for c in a.cons if c.kind == kind and not c.strict)
    stats.update(units=a.counts["units"], esc_units=a.counts["esc_units"],
                 dead_escapes=sum(c.dead for c in a.cons), kept=sum(1 for c in kept if c.strict),
                 ns_kept=sum(1 for c in kept if not c.strict), **dict(sel), clauses=len(added),
                 aux=w.next - n - 1, reduced_hard=len(a.hard), reduced_soft=len(a.soft),
                 kept_delay=dict(sorted(Counter(str(c.delay) for c in kept).items())))
    out = Instance(num_vars=w.next - 1, hard=list(inst.hard) + added, soft=list(inst.soft))
    return Result(out, stats, a, kept, w)


def encode(inst: Instance, opts) -> tuple[Instance, dict]:
    r = encode_detail(inst, opts)
    return r.out, r.stats


def encode_text(inst: Instance, opts, comments: tuple[str, ...] = ()) -> tuple[str, dict]:
    out, stats = encode(inst, opts)
    buf = io.StringIO()
    write_wcnf(out, buf, comments + ("acdcw " + json.dumps(stats, separators=(", ", ": ")),))
    return buf.getvalue(), stats


def parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("instance")
    ap.add_argument("-o", "--output", help="the output file (default: standard output)")
    ap.add_argument("--format", default="auto", choices=("auto", "wcnf", "cnf", "maxcut"))
    ap.add_argument("--none", action="store_true", help="write the formula without constraints")
    ap.add_argument("--no-nonstrict", action="store_true", help="the strict constraints only")
    ap.add_argument("--budget", type=float, default=2.0, help="strict kind: times the reduced formula's clauses")
    ap.add_argument("--nonstrict-budget", type=float, default=2.0, help="non-strict kind, the same")
    ap.add_argument("--max-delay", type=int, default=5, help="the delay gate; -1: none")
    ap.add_argument("--no-gate-hard-only", dest="gate_hard_only", action="store_false",
                    help="gate also formulas without hard clauses")
    ap.add_argument("--no-order-delay", dest="order_delay", action="store_false")
    ap.add_argument("--order-degree", type=int, default=-1, help="-1 lowest degree first, 1 highest, 0 none")
    ap.add_argument("--delay-like-maxacdc", action="store_true", help="MaxACDC's delay formula")
    ap.add_argument("--max-terms", type=int, default=12)
    ap.add_argument("--max-sets", type=int, default=100000)
    ap.add_argument("--orient-short", action="store_true",
                    help="orient by unit and binary soft clauses only (MaxACDC's -acdc-orient-short, the rule until 21 Nov)")
    return ap


def main(argv: list[str] | None = None) -> int:
    opts = parser().parse_args(argv)
    inst = read_input(opts.instance, opts.format)
    command = "acdcw.py " + " ".join(sys.argv[1:] if argv is None else argv)
    text, _ = encode_text(inst, opts, (command,))
    if opts.output:
        Path(opts.output).write_text(text)
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
