#!/usr/bin/env python3
"""The necessity test of the constraints in the lookahead (C13, step 7b).

Reads a trace of the fork (`maxacdc -acdc-fixed -acdc-lookahead -acdc-trace=<file>`,
see c13_trace.py) and asks, for each contradiction of the lookahead that it
records, whether the constraints were necessary for it. The plan and the
reasons are in solver/PLAN.md, C13, step 7. Every test is offline: the solver
only writes the trace.

A contradiction is a group S of soft literals that cannot be satisfied together,
or a fix or a unit, a clause C that the lookahead learned. The refuted
assumptions A are S, or the negation of C. For each, the trace has

    N   the node's assignment (all literals of the trail, aux variables included),
    D   the clause database at that time, learned clauses included,
    D0  the clauses at the start of the search (the instance's own),
    E   the explanations of the constraints used in the iteration (clauses of
        their families; they are not in D).

Checks of the trace and of this tool (they must hold for every contradiction):
    - unit propagation on D, E, N and A ends in a conflict (the explanations
      reproduce what the solver found);
    - for a contradiction that did not use a constraint, unit propagation on D, N
      and A alone ends in a conflict.

Classes, for a formula F, D or D0:
    N  not needed       unit propagation on F, N and A ends in a conflict;
    P  by propagation   it does not, but F, N and A are unsatisfiable (a SAT
                        solver, z3, decides): the constraints made it visible to
                        propagation, which is all the lookahead uses;
    L  logical          F, N and A are satisfiable: the contradiction exists only
                        because of the constraints.
    U  unknown          z3 gave up (timeout).
With D0 anything beyond the instance counts for the constraints, MaxCDCL's own
learned clauses included (an upper bound on what they contribute); with D what a
constraint-derived learned clause refutes counts as not needed (a lower bound).

Usage: c13_necessity.py TRACE [--name NAME] [--csv results/c13_necessity.csv]
                              [--limit N] [--timeout MS] [--no-sat] [--progress]
"""
import argparse
import csv
import os
import sys
import time
from collections import Counter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import c13_trace as T  # noqa: E402


class Cl:
    """A clause of the propagation: a list of literals whose first two are watched."""
    __slots__ = ("l",)

    def __init__(self, lits):
        self.l = lits


class Prop:
    """Unit propagation with two watched literals over a set of clauses.

    Literals are the solver's numbers: 2 * variable, plus 1 if negated. Clauses
    are added and removed with no literal assigned. The assignment is a trail
    that can be cut back, so the propagation of the node's assignment is done once
    and each test goes on from it.
    """

    def __init__(self, nvars):
        self.nvars = nvars
        self.val = [0] * (2 * nvars)  # 1 true, -1 false, 0 open; kept for both polarities
        self.watch = [[] for _ in range(2 * nvars)]  # the clauses that watch a literal
        self.by_hash = {}  # the hash of a clause of the database -> its clauses
        self.trail = []
        self.qhead = 0

    def grow(self, nvars):
        """More variables (the encodings of the bound add some during the search)."""
        if nvars > self.nvars:
            extra = nvars - self.nvars
            self.val.extend([0] * (2 * extra))
            self.watch.extend([] for _ in range(2 * extra))
            self.nvars = nvars

    # the database
    def add(self, h, lits):
        assert not self.trail, "clauses are added with nothing assigned"
        c = list(lits)
        cl = Cl(c)
        self.watch[c[0]].append(cl)
        self.watch[c[1]].append(cl)
        self.by_hash.setdefault(h, []).append(cl)

    def remove(self, h):
        """Remove one clause with this hash; False if there is none."""
        assert not self.trail
        cls = self.by_hash.get(h)
        if not cls:
            return False
        cl = cls.pop()
        if not cls:
            del self.by_hash[h]
        c = cl.l
        self.watch[c[0]].remove(cl)
        self.watch[c[1]].remove(cl)
        return True

    def items(self):
        return [(h, tuple(cl.l)) for h, cls in self.by_hash.items() for cl in cls]

    def clauses(self):
        return [tuple(cl.l) for cls in self.by_hash.values() for cl in cls]

    # the assignment
    def assign(self, l):
        self.val[l] = 1
        self.val[l ^ 1] = -1
        self.trail.append(l)

    def undo_to(self, mark):
        val = self.val
        for l in self.trail[mark:]:
            val[l] = 0
            val[l ^ 1] = 0
        del self.trail[mark:]
        if self.qhead > mark:
            self.qhead = mark

    def reset(self):
        self.undo_to(0)

    def propagate(self):
        """Go on to the fixpoint; False if a clause is falsified."""
        val, watch, trail = self.val, self.watch, self.trail
        q = self.qhead
        while q < len(trail):
            fl = trail[q] ^ 1  # the literal that has become false
            q += 1
            ws = watch[fl]
            n = len(ws)
            i = j = 0
            while i < n:
                cl = ws[i]
                i += 1
                c = cl.l
                if c[0] == fl:
                    c[0] = c[1]
                    c[1] = fl
                first = c[0]
                if val[first] == 1:
                    ws[j] = cl
                    j += 1
                    continue
                for k in range(2, len(c)):
                    lk = c[k]
                    if val[lk] != -1:  # a new literal to watch
                        c[1] = lk
                        c[k] = fl
                        watch[lk].append(cl)
                        break
                else:
                    ws[j] = cl
                    j += 1
                    if val[first] == -1:  # every literal is false
                        while i < n:
                            ws[j] = ws[i]
                            j += 1
                            i += 1
                        del ws[j:]
                        self.qhead = len(trail)
                        return False
                    val[first] = 1  # a unit clause
                    val[first ^ 1] = -1
                    trail.append(first)
            del ws[j:]
        self.qhead = q
        return True

    def assume_all(self, lits):
        """Assign the literals (the node's assignment) and propagate; False on a conflict."""
        val = self.val
        for l in lits:
            v = val[l]
            if v == -1:
                return False
            if v == 0:
                self.assign(l)
        return self.propagate()

    # clauses that live for one test
    def add_temp(self, lits):
        """Add a clause at the current assignment. Returns (clause or None, ok):
        ok is False if every literal is false."""
        val = self.val
        c = list(dict.fromkeys(lits))
        if any((l ^ 1) in c for l in c):
            return None, True  # a tautology
        c.sort(key=lambda l: 0 if val[l] == 1 else (1 if val[l] == 0 else 2))
        if val[c[0]] == -1:
            return None, False
        if len(c) == 1:
            if val[c[0]] == 0:
                self.assign(c[0])
            return None, True
        cl = Cl(c)
        self.watch[c[0]].append(cl)
        self.watch[c[1]].append(cl)
        if val[c[0]] == 0 and val[c[1]] == -1:  # a unit under the current assignment
            self.assign(c[0])
        return cl, True

    def remove_temp(self, cl):
        c = cl.l
        self.watch[c[0]].remove(cl)
        self.watch[c[1]].remove(cl)


def refuted(u, base_ok, assume, extra=()):
    """True if unit propagation on u (at the node's assignment) with the extra
    clauses and the assumptions ends in a conflict. u is left as it was."""
    if not base_ok:
        return True  # the node's assignment alone conflicts
    mark = len(u.trail)
    temps = []
    conflict = False
    for c in extra:
        cl, ok = u.add_temp(c)
        if cl is not None:
            temps.append(cl)
        if not ok:
            conflict = True
            break
    if not conflict:
        conflict = not u.propagate()
    if not conflict:
        for l in assume:
            v = u.val[l]
            if v == -1:
                conflict = True
                break
            if v == 0:
                u.assign(l)
                if not u.propagate():
                    conflict = True
                    break
    for cl in temps:
        u.remove_temp(cl)
    u.undo_to(mark)
    return conflict


def dimacs(nvars, clauses):
    lines = [f"p cnf {nvars} {len(clauses)}"]
    for c in clauses:
        lines.append(" ".join(str(-(l >> 1) - 1 if l & 1 else (l >> 1) + 1) for l in c) + " 0")
    return "\n".join(lines) + "\n"


class Sat:
    """z3 on a clause set, with assumptions. The clauses are loaded as DIMACS text,
    which is fast; z3 names the variables k!1, k!2, ... and the constants are the
    same in every parse, so the table of literals is built once."""

    def __init__(self, nvars, timeout_ms):
        import z3  # imported here: the tests of the propagation do not need it
        self.z3 = z3
        self.nvars = nvars
        self.timeout = timeout_ms
        self.expr = [None] * (2 * nvars)

    def grow(self, nvars):
        if nvars > self.nvars:
            self.expr.extend([None] * (2 * (nvars - self.nvars)))
            self.nvars = nvars

    def load(self, clauses):
        z3 = self.z3
        s = z3.Solver()
        s.set("timeout", self.timeout)
        s.from_string(dimacs(self.nvars, clauses))
        if self._missing(clauses):
            self._map(s)
        return s

    def _missing(self, clauses):
        e = self.expr
        return any(e[l] is None for c in clauses for l in c)

    def _map(self, s):
        z3 = self.z3
        for a in s.assertions():
            lits = a.children() if z3.is_or(a) else [a]
            for x in lits:
                v = x.arg(0) if z3.is_not(x) else x
                name = v.decl().name()
                if not name.startswith("k!"):
                    raise RuntimeError(f"unexpected variable name {name} in the DIMACS parse of z3")
                idx = int(name[2:]) - 1
                self.expr[2 * idx] = v
                self.expr[2 * idx + 1] = z3.Not(v)

    def check(self, s, lits):
        """'sat', 'unsat' or 'unknown' for the clauses of s with the literals assumed."""
        z3 = self.z3
        ex = [self.expr[l] for l in lits if self.expr[l] is not None]  # a variable that no clause has is free
        r = s.check(*ex)
        return "sat" if r == z3.sat else ("unsat" if r == z3.unsat else "unknown")


KINDS = {0: "g", 1: "f", 2: "f"}  # a group; a fix or a unit


def analyze(path, on_group=None, limit=None, timeout_ms=20000, use_sat=True, progress=False):
    """Replay the trace and test every contradiction it records.

    Returns (summary, problems). on_group(info) is called for each one, with a dict
    of what was tested (the tests of this tool use it).
    """
    t0 = time.time()
    data = T.read_bytes(path)
    problems = []
    cnt = Counter()
    examples = []
    nvars = None
    ud = u0 = None  # propagation over D and over D0
    sat = None
    pend = []  # database events since the node's assignment was last propagated
    n_cur = []
    n_dirty = True
    ok_d = ok_0 = True
    d0_items = None
    z0 = zd = None
    trailer = None
    call = None
    done = 0

    def apply(events):
        for ev in events:
            if ev[0] == "A":
                ud.add(ev[1], ev[2])
            elif not ud.remove(ev[1]):
                problems.append(f"call {call}: a clause is removed that the database does not have")

    for rec in T.records(data):
        tag = rec[0]
        if tag == "H":
            if nvars is None:
                nvars = rec[1]
                ud = Prop(nvars)
                if use_sat:
                    sat = Sat(nvars, timeout_ms)
            else:  # more variables
                nvars = max(nvars, rec[1])
                ud.grow(nvars)
                if u0 is not None:
                    u0.grow(nvars)
                if sat is not None:
                    sat.grow(nvars)
        elif tag in ("A", "R"):
            if d0_items is None:
                apply([rec])  # before the end of D0 nothing is assigned
            else:
                pend.append(rec)
        elif tag == "Z":
            d0_items = ud.items()
            u0 = Prop(nvars)
            for h, c in d0_items:
                u0.add(h, c)
            if use_sat:
                z0 = sat.load([c for _, c in d0_items])
        elif tag == "C":
            _, call, _level, prefix, new = rec
            n_cur = n_cur[:prefix] + list(new)
            n_dirty = True
        elif tag == "T":
            trailer = dict(zip(T.FIELDS, rec[1]))
        elif tag == "K":
            if limit is not None and done >= limit:
                break
            _, kcall, kind, used, assumed, s_lits, learned, expl = rec
            if u0 is None:
                problems.append("a contradiction before the end of D0")
                break
            if pend or n_dirty:
                ud.reset()
                if pend:
                    apply(pend)
                    pend.clear()
                    zd = None
                ok_d = ud.assume_all(n_cur)
                if n_dirty:
                    u0.reset()
                    ok_0 = u0.assume_all(n_cur)
                    if not ok_0:
                        cnt["n_inconsistent_d0"] += 1
                if not ok_d:
                    cnt["n_inconsistent_d"] += 1
                n_dirty = False
            assume = tuple(s_lits) if kind == 0 else tuple(l ^ 1 for l in learned)
            with_e = refuted(ud, ok_d, assume, expl)
            b_d = refuted(ud, ok_d, assume) if expl else with_e
            b_0 = refuted(u0, ok_0, assume)
            ks = KINDS[kind]
            cnt[(ks, used, "n")] += 1
            if not with_e:
                cnt["e_check_failed"] += 1
                if len(examples) < 5:
                    examples.append((kcall, kind, used))
            if not used:
                cnt["unused_n"] += 1
                if not b_d:
                    cnt["unused_not_refuted"] += 1
            cls_d = cls_0 = None
            if b_d:
                cls_d = "N"
            elif use_sat:
                if zd is None:
                    zd = sat.load(ud.clauses())
                r = sat.check(zd, n_cur + list(assume))
                cls_d = {"sat": "L", "unsat": "P", "unknown": "U"}[r]
            if b_0:
                cls_0 = "N"
            elif use_sat:
                r = sat.check(z0, n_cur + list(assume))
                cls_0 = {"sat": "L", "unsat": "P", "unknown": "U"}[r]
            cnt[(ks, used, "D", cls_d)] += 1
            cnt[(ks, used, "D0", cls_0)] += 1
            if on_group is not None:
                on_group({"call": kcall, "kind": kind, "used": used, "assumed": assumed, "S": s_lits, "L": learned,
                          "E": expl, "N": list(n_cur), "A": assume, "with_e": with_e, "b_d": b_d, "b_0": b_0,
                          "class_d": cls_d, "class_0": cls_0, "D": ud.clauses(), "D0": [c for _, c in d0_items],
                          "nvars": nvars})
            done += 1
            if progress and done % 20000 == 0:
                print(f"  {done} contradictions tested, {time.time() - t0:.0f} s", file=sys.stderr)
    if cnt["e_check_failed"]:
        problems.append(f"{cnt['e_check_failed']} contradictions that unit propagation on D, E, N and A does not reproduce "
                        f"(first: {examples})")
    if cnt["unused_not_refuted"]:
        problems.append(f"{cnt['unused_not_refuted']} unused contradictions that unit propagation on D, N and A does not refute")
    if cnt["n_inconsistent_d"] or cnt["n_inconsistent_d0"]:
        problems.append("the node's assignment conflicts with the database "
                        f"(D: {cnt['n_inconsistent_d']} calls, D0: {cnt['n_inconsistent_d0']})")
    summary = {"trailer": trailer, "tested": done, "seconds": round(time.time() - t0, 1), "counts": cnt}
    return summary, problems


COLUMNS = ["name", "calls", "contradictions", "used", "logged", "tested",
           "g_used", "g_used_D_N", "g_used_D_P", "g_used_D_L", "g_used_D_U", "g_used_D0_N", "g_used_D0_P", "g_used_D0_L", "g_used_D0_U",
           "f_used", "f_used_D_N", "f_used_D_P", "f_used_D_L", "f_used_D_U", "f_used_D0_N", "f_used_D0_P", "f_used_D0_L", "f_used_D0_U",
           "unused", "unused_not_refuted", "e_check_failed", "seconds"]


def row(name, summary):
    c = summary["counts"]
    t = summary["trailer"] or {}
    r = {"name": name, "calls": t.get("calls", ""), "contradictions": t.get("contradictions", ""), "used": t.get("used", ""),
         "logged": t.get("logged", ""), "tested": summary["tested"], "unused": c["unused_n"],
         "unused_not_refuted": c["unused_not_refuted"], "e_check_failed": c["e_check_failed"], "seconds": summary["seconds"]}
    for ks in ("g", "f"):
        r[f"{ks}_used"] = c[(ks, 1, "n")]
        for f in ("D", "D0"):
            for cl in ("N", "P", "L", "U"):
                r[f"{ks}_used_{f}_{cl}"] = c[(ks, 1, f, cl)]
    return r


def write_csv(path, r):
    rows = []
    if os.path.exists(path):
        with open(path, newline="") as f:
            rows = [x for x in csv.DictReader(f) if x["name"] != r["name"]]
    rows.append({k: r.get(k, "") for k in COLUMNS})
    with open(path, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=COLUMNS)
        w.writeheader()
        w.writerows(rows)


def report(name, summary):
    c = summary["counts"]
    t = summary["trailer"] or {}
    print(f"{name}: {t.get('contradictions', '?')} contradictions in the run, {t.get('used', '?')} used a constraint; "
          f"{summary['tested']} tested in {summary['seconds']} s")
    for ks, label in (("g", "used groups"), ("f", "used fixes and units")):
        n = c[(ks, 1, "n")]
        if not n:
            continue
        print(f"  {label}: {n}")
        for f, what in (("D", "the database with its learned clauses"), ("D0", "the instance's clauses")):
            parts = [(f"{cl}={c[(ks, 1, f, cl)]}") for cl in ("N", "P", "L", "U")]
            print(f"    formula {f} ({what}): not needed/by propagation/logical/unknown: " + ", ".join(parts))
    print(f"  unused contradictions tested: {c['unused_n']}, not refuted by propagation: {c['unused_not_refuted']}")
    print(f"  explanations that do not reproduce the contradiction: {c['e_check_failed']}")


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("trace")
    ap.add_argument("--name")
    ap.add_argument("--csv")
    ap.add_argument("--limit", type=int)
    ap.add_argument("--timeout", type=int, default=20000, help="z3 timeout per check, in ms")
    ap.add_argument("--no-sat", action="store_true")
    ap.add_argument("--progress", action="store_true")
    a = ap.parse_args(argv[1:])
    name = a.name or os.path.basename(a.trace)
    summary, problems = analyze(a.trace, limit=a.limit, timeout_ms=a.timeout, use_sat=not a.no_sat, progress=a.progress)
    report(name, summary)
    if a.csv:
        write_csv(a.csv, row(name, summary))
    if problems:
        print("PROBLEMS:")
        for p in problems:
            print("  " + p)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
