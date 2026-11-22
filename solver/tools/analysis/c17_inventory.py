#!/usr/bin/env python3
"""C17, step 1: the inventory of the constraints on instances with hard clauses (solver/PLAN.md, C17, step 1).

    python3 -I tools/analysis/c17_inventory.py run [--jobs 6] [--dives 10] [--limit N] [--family F ...]
    python3 -I tools/analysis/c17_inventory.py report
    python3 -I tools/analysis/c17_inventory.py selftest [--count 300] [--seed 1]   # brute force on small instances

The instances are the C17 sample (data/README.md, section 7); one row per instance in results/c17_inventory.csv.

Today (the fork, -acdc-fixed -acdc-dump). Where the fork builds the constraints (pcInit, after MaxCDCL's
preprocessing has eliminated variables by resolution), each variable of the file is: gone (eliminated before),
fixed (at level 0), hard (in a hard clause: no constraint), long (in a soft clause of three or more literals: no
constraint), negative (the constraint fixes l_v at level 0), never (the constraint can never act) or constraint.

Lemma 2.4' (the design notes, section 1), computed here from the file after unit propagation over the hard
clauses. Every unassigned variable v gets, for an orientation l,
    C(l):  l,  or  sum_{soft (l v D)} [D = 0] + sum_{soft (-l v E)} [E = 1] <= d(-l) - d1(l) - 1,
           or  a hard clause (-l v R) has all of R false (an escape).
One-literal terms are merged and complementary ones cancelled, as in the fork. Three orientations: the fork's (the
sign of g_v from the soft units and, since C43 (21 Nov), the soft clauses of two or more literals, before it the
binary ones only (ORIENT_SHORT); g_v = 0 gives the positive literal), the one with the
fewest hard clauses containing -l (ties: the fork's), and the fork's with only its ties (g_v = 0) broken by the
fewest hard clauses containing -l. The kinds:
  fixed       bound < 0 and no escape: the constraint fixes l (the pure-literal case of C16, step 6);
  preference  bound < 0 with escapes: "l, unless a hard clause needs -l" (every variable in no soft clause);
  bound       bound >= 0: a counting constraint, with or without escapes;
and among the last two the void ones, which can never cut: by count (no more terms than the bound), by an
at-least-one clause (a hard clause (l v Q) whose every literal q is the complement of a binary escape (-l v -q):
the exactly-one pattern), or by unit propagation (l false propagates some R to all false). Failed (l false gives
a conflict by unit propagation over the hard clauses alone) is counted apart.
A preference constraint whose hard clauses with -l are all binary, (-l v r), is the clause (l v -r v ...)
(pref_clause).

Prune share: random dives from the root (a random unassigned variable gets a random value, then unit propagation
over the hard clauses; on a conflict the other value; if both conflict, the dive ends). When 10%, 25% and 50% of
the variables free at the root are assigned, a constraint prunes the partial assignment if l is false, every
escape has a true literal in R (so none can still become all false), and more terms are true than the bound
allows ([D = 0] when all of D is false, [E = 1] when a literal of E is true). The fixed kind is left out: it acts
at the root. Today's rule is the same rule for the variables in no hard clause and no soft clause longer than two,
without escapes, in the fork's orientation; on the file, not after MaxCDCL's preprocessing. A void constraint that
prunes would be an error of this script (void_pruned, must be 0).
"""
from __future__ import annotations

import argparse
import csv
import random
import statistics as st
import subprocess
import sys
import threading
from collections import Counter
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

SOLVER = Path(__file__).resolve().parents[2]
REPO = SOLVER.parent
sys.path.insert(0, str(SOLVER / "tools"))
from wcnf import read  # noqa: E402

FORK = SOLVER / "maxacdc" / "code" / "simp" / "maxacdc"
DATA = REPO / "data" / "mse"
CSV = SOLVER / "results" / "c17_inventory.csv"
FAMILIES = ["maxclique", "maxone", "kbtree", "drmx-cryptogen", "drmx-atmostk", "routing", "frb",
            "logic-synthesis", "max-realizability", "wqueens"]
FRACTIONS = (0.10, 0.25, 0.50)
TODAY_KINDS = ("gone", "fixed", "hard", "long", "negative", "never", "constraint")
ORIENTS = ("fork", "min", "tie")
# C43 (21 Nov): the fork orients by its soft units, counted twice, and its soft clauses of two or more literals;
# True gives its rule until then, the binary soft clauses only (MaxACDC's -acdc-orient-short)
ORIENT_SHORT = False
LABEL = {"fork": "fork's orientation", "min": "fewest escapes", "tie": "fork's, ties by fewest escapes"}
SETS = ("today",) + ORIENTS


def instances(families, limit):
    out = []
    for f in families:
        files = sorted((DATA / f / "maxsat_instances").rglob("*.wcnf"))
        out += [(f, p) for p in (files[:limit] if limit else files)]
    return out


# --------------------------------------------------------------------------------------------------- today: the fork
def today(path: Path, nvars: int, timeout: float = 300.0):
    """The fork's view at pcInit, read from its dump; the run is stopped once every variable's line is in."""
    p = subprocess.Popen([str(FORK), "-acdc-fixed", "-acdc-dump", str(path)], stdout=subprocess.PIPE,
                         stderr=subprocess.DEVNULL, text=True)
    timer = threading.Timer(timeout, p.kill)
    timer.start()
    gone, kinds, seen = set(), Counter(), 0
    try:
        for line in p.stdout:
            if not line.startswith("c acdc-dump "):
                continue
            f = line.split()[2:]
            if f[0] == "gone":
                gone = {int(x) for x in f[1:-1]}
            elif f[0] == "var":
                v, s = int(f[1]), f[2]
                kinds["gone" if v in gone else s] += 1
                seen += 1
                if seen == nvars:
                    break
    finally:
        timer.cancel()
        p.kill()
        p.wait()
    return kinds, seen == nvars


# ------------------------------------------------------------------------------------------ unit propagation (2WL)
class Prop:
    def __init__(self, n, clauses):
        self.val = [0] * (n + 1)  # the value of the positive literal: 1, -1, or 0 (unassigned)
        self.clauses = [list(c) for c in clauses if len(c) >= 2]
        self.watches = {}
        for i, c in enumerate(self.clauses):
            self.watches.setdefault(c[0], []).append(i)
            self.watches.setdefault(c[1], []).append(i)
        self.trail, self.qhead = [], 0
        self.root_units = [c[0] for c in clauses if len(c) == 1]
        self.empty = any(len(c) == 0 for c in clauses)

    def value(self, lit):
        v = self.val[abs(lit)]
        return v if lit > 0 else -v

    def assign(self, lit):
        """False if lit is already false."""
        x = self.value(lit)
        if x == 1:
            return True
        if x == -1:
            return False
        self.val[abs(lit)] = 1 if lit > 0 else -1
        self.trail.append(lit)
        return True

    def propagate(self):
        """False on a conflict."""
        val = self.val
        while self.qhead < len(self.trail):
            p = self.trail[self.qhead]
            self.qhead += 1
            false_lit = -p
            ws = self.watches.get(false_lit)
            if not ws:
                continue
            i = j = 0
            while i < len(ws):
                ci = ws[i]
                i += 1
                c = self.clauses[ci]
                if c[0] == false_lit:
                    c[0], c[1] = c[1], c[0]
                first = c[0]
                fv = val[abs(first)] if first > 0 else -val[abs(first)]
                if fv == 1:
                    ws[j] = ci
                    j += 1
                    continue
                moved = False
                for k in range(2, len(c)):
                    lk = c[k]
                    if (val[abs(lk)] if lk > 0 else -val[abs(lk)]) != -1:
                        c[1], c[k] = lk, c[1]
                        self.watches.setdefault(lk, []).append(ci)
                        moved = True
                        break
                if moved:
                    continue
                ws[j] = ci
                j += 1
                if fv == -1:
                    while i < len(ws):
                        ws[j] = ws[i]
                        j += 1
                        i += 1
                    del ws[j:]
                    return False
                self.val[abs(first)] = 1 if first > 0 else -1
                self.trail.append(first)
            del ws[j:]
        return True

    def backtrack(self, pos):
        for lit in self.trail[pos:]:
            self.val[abs(lit)] = 0
        del self.trail[pos:]
        self.qhead = min(self.qhead, pos)


# ------------------------------------------------------------------------------------------------ the constraints
def normalize(lits):
    s = set(lits)
    if any(-x in s for x in s):
        return None  # a tautology
    return tuple(sorted(s, key=abs))


def reduce_at(clauses, prop):
    """The clauses under the root assignment: satisfied ones dropped, false literals removed."""
    out = []
    for c in clauses:
        if any(prop.value(x) == 1 for x in c):
            continue
        out.append(tuple(x for x in c if prop.value(x) == 0))
    return out


class Constraint:
    __slots__ = ("var", "lit", "bound", "lits", "conj", "disj", "esc", "kind", "void")

    def nterms(self):
        return sum(self.lits.values()) + len(self.conj) + len(self.disj)


def build(v, lit, soft, soft_occ, hard, hard_occ):
    c = Constraint()
    c.var, c.lit, c.esc = v, lit, [tuple(x for x in hard[i] if x != -lit) for i in hard_occ.get(-lit, ())]
    d_pos = d1_pos = d_neg = 0
    c.lits, c.conj, c.disj = Counter(), [], []
    for i in soft_occ.get(lit, ()):
        d_pos += 1
        rest = [x for x in soft[i] if x != lit]
        if not rest:
            d1_pos += 1
        elif len(rest) == 1:
            c.lits[-rest[0]] += 1  # [D = 0] for D = (u) is the literal -u
        else:
            c.conj.append(tuple(-x for x in rest))  # [D = 0]: all of D false
    for i in soft_occ.get(-lit, ()):
        d_neg += 1
        rest = [x for x in soft[i] if x != -lit]
        if len(rest) == 1:
            c.lits[rest[0]] += 1  # [E = 1] for E = (w) is the literal w
        elif len(rest) > 1:
            c.disj.append(tuple(rest))  # [E = 1]: some literal of E true
    bound = d_neg - d1_pos - 1
    for x in list(c.lits):
        if x > 0 and -x in c.lits:
            m = min(c.lits[x], c.lits[-x])
            c.lits[x] -= m
            c.lits[-x] -= m
            bound -= m
    c.lits = Counter({x: w for x, w in c.lits.items() if w > 0})
    c.bound = bound
    if bound < 0:
        c.kind = "fixed" if not c.esc else "preference"
    else:
        c.kind = "bound"
    c.void = ""
    return c


def classify_void(c, prop, hard, hard_occ):
    if c.kind == "fixed":
        return
    if c.kind == "bound" and c.nterms() <= c.bound:
        c.void = "count"
        return
    binary = {r[0] for r in c.esc if len(r) == 1}
    if binary:
        for i in hard_occ.get(c.lit, ()):
            q = [x for x in hard[i] if x != c.lit]
            if q and all(-x in binary for x in q):
                c.void = "alo"
                return
    pos = len(prop.trail)
    ok = prop.assign(-c.lit) and prop.propagate()
    if not ok:
        c.void = "failed"
    elif any(all(prop.value(x) == -1 for x in r) for r in c.esc):
        c.void = "up"
    prop.backtrack(pos)


def prunes(c, value):
    """Does c prune the partial assignment? Also its slack against the open terms, if it does not."""
    if value(c.lit) != -1:
        return False, None
    for r in c.esc:
        if not any(value(x) == 1 for x in r):
            return False, None
    true = open_ = 0
    for x, w in c.lits.items():
        vx = value(x)
        if vx == 1:
            true += w
        elif vx == 0:
            open_ += w
    for t in c.conj:
        vs = [value(x) for x in t]
        if -1 in vs:
            continue
        if 0 in vs:
            open_ += 1
        else:
            true += 1
    for t in c.disj:
        vs = [value(x) for x in t]
        if 1 in vs:
            true += 1
        elif 0 in vs:
            open_ += 1
    if true > c.bound:
        return True, None
    need = c.bound + 1 - true
    return False, (need / open_ if open_ else None)


# --------------------------------------------------------------------------------------------------- one instance
def setup(n, hard_in, soft_in):
    """Unit propagation over the hard clauses at the root, the reduced clauses, and the constraints of every
    set, classified; None on a conflict at the root."""
    prop = Prop(n, hard_in)
    if prop.empty or not (all(prop.assign(u) for u in prop.root_units) and prop.propagate()):
        return None
    root = len(prop.trail)
    hard = reduce_at(hard_in, prop)
    soft = [c for c in reduce_at(soft_in, prop) if c]
    hard_occ, soft_occ = {}, {}
    for i, h in enumerate(hard):
        for x in h:
            hard_occ.setdefault(x, []).append(i)
    for i, c in enumerate(soft):
        for x in c:
            soft_occ.setdefault(x, []).append(i)
    free = [v for v in range(1, n + 1) if prop.val[v] == 0]
    cons = {o: [] for o in SETS}
    for v in free:
        d1 = lambda x: sum(1 for i in soft_occ.get(x, ()) if len(soft[i]) == 1)  # noqa: E731
        d2 = lambda x: sum(1 for i in soft_occ.get(x, ())  # noqa: E731
                           if len(soft[i]) == 2 or (len(soft[i]) > 2 and not ORIENT_SHORT))  # C43
        g = d2(v) - d2(-v) + 2 * (d1(v) - d1(-v))
        fork = v if g >= 0 else -v
        hf, hm = len(hard_occ.get(-fork, ())), len(hard_occ.get(fork, ()))
        mn = fork if hf <= hm else -fork
        cf = build(v, fork, soft, soft_occ, hard, hard_occ)
        cm = cf if mn == fork else build(v, mn, soft, soft_occ, hard, hard_occ)
        cons["fork"].append(cf)
        cons["min"].append(cm)
        cons["tie"].append(cf if g != 0 else cm)
        in_hard = bool(hard_occ.get(v)) or bool(hard_occ.get(-v))
        in_long = any(len(soft[i]) >= 3 for x in (v, -v) for i in soft_occ.get(x, ()))
        if not in_hard and not in_long:
            cons["today"].append(cf)
    for o in ORIENTS:
        for c in cons[o]:
            if not c.void:
                classify_void(c, prop, hard, hard_occ)
    return {"prop": prop, "root": root, "hard": hard, "soft": soft, "soft_occ": soft_occ, "free": free,
            "cons": cons}


def holds(c, value):
    """Does the full assignment satisfy C(l)?"""
    if value(c.lit) == 1 or any(all(value(x) == -1 for x in r) for r in c.esc):
        return True
    true = sum(w for x, w in c.lits.items() if value(x) == 1)
    true += sum(1 for t in c.conj if all(value(x) == 1 for x in t))
    true += sum(1 for t in c.disj if any(value(x) == 1 for x in t))
    return true <= c.bound


def direct(lit, soft, hard, value):
    """Lemma 2.4' read off the clauses, without merging or cancelling terms: l, or the sum of the terms is at
    most d(-l) - d1(l) - 1 + (d(l) + 1) * #{hard (-l v R) with R false}."""
    if value(lit) == 1:
        return True
    pos = [c for c in soft if lit in c]
    neg = [c for c in soft if -lit in c]
    lhs = sum(1 for c in pos if len(c) > 1 and all(value(x) == -1 for x in c if x != lit))
    lhs += sum(1 for c in neg if len(c) > 1 and any(value(x) == 1 for x in c if x != -lit))
    esc = sum(1 for h in hard if -lit in h and all(value(x) == -1 for x in h if x != -lit))
    return lhs <= len(neg) - sum(1 for c in pos if len(c) == 1) - 1 + (len(pos) + 1) * esc


def selftest(count=300, seed=1):
    """Brute force on small random instances: each constraint as built (merged and cancelled terms, escapes)
    agrees with Lemma 2.4' read off the clauses on every feasible assignment; in every orientation, some optimal
    assignment satisfies all constraints together; a void constraint holds on every feasible assignment; a
    failed literal is true in every feasible assignment."""
    rng = random.Random(seed)
    checked = Counter()
    for k in range(count):
        n = rng.randint(3, 9)
        lit = lambda: rng.choice((1, -1)) * rng.randint(1, n)  # noqa: E731
        hard_in = [h for h in (normalize([lit() for _ in range(rng.choice((2, 2, 3)))])
                               for _ in range(rng.randint(0, 2 * n))) if h is not None]
        soft_in = [c for c in (normalize([lit() for _ in range(rng.choice((1, 1, 2, 2, 3, 4)))])
                               for _ in range(rng.randint(1, 3 * n))) if c is not None]
        s = setup(n, hard_in, soft_in)
        if s is None:
            continue
        prop, root = s["prop"], s["root"]
        fixed = dict((abs(x), 1 if x > 0 else -1) for x in prop.trail[:root])
        feasible = []
        for m in range(2 ** n):
            val = [0] + [1 if (m >> i) & 1 else -1 for i in range(n)]
            if any(fixed.get(v, val[v]) != val[v] for v in fixed):
                continue
            value = lambda x, val=val: val[abs(x)] if x > 0 else -val[abs(x)]  # noqa: E731
            if all(any(value(x) == 1 for x in h) for h in hard_in):
                feasible.append((sum(1 for c in soft_in if any(value(x) == 1 for x in c)), value))
        if not feasible:
            continue
        best = max(sc for sc, _ in feasible)
        for o in ORIENTS:
            cs = s["cons"][o]
            ok = any(sc == best and all(holds(c, value) for c in cs) for sc, value in feasible)
            assert ok, f"instance {k}, {o}: no optimal assignment satisfies all constraints"
            for c in cs:
                for _, value in feasible:
                    assert holds(c, value) == direct(c.lit, s["soft"], s["hard"], value), \
                        f"instance {k}, {o}: the constraint of {c.var} differs from Lemma 2.4'"
                if c.void == "failed":
                    assert all(value(c.lit) == 1 for _, value in feasible), f"instance {k}: failed literal"
                elif c.void:
                    assert all(holds(c, value) for _, value in feasible), f"instance {k}: void {c.void}"
                checked[c.void or c.kind] += 1
    print("selftest passed:", dict(checked))
    return 0


def analyze(job):
    family, path, dives = job
    inst = read(str(path))
    hard_in = [h for h in (normalize(c) for c in inst.hard) if h is not None]
    soft_in = [(w, s) for w, s in ((w, normalize(c)) for w, c in inst.soft) if s is not None]
    n = max([abs(x) for c in inst.hard for x in c] + [abs(x) for _, c in inst.soft for x in c] + [0])
    row = {"family": family, "instance": str(path.relative_to(DATA)), "vars": n, "hard": len(inst.hard),
           "soft": len(inst.soft), "soft_long": sum(1 for _, c in inst.soft if len(c) >= 3),
           "weighted": int(any(w != 1 for w, _ in inst.soft))}
    kinds, complete = today(path, n)
    for k in TODAY_KINDS:
        row[f"today_{k}"] = kinds.get(k, 0)
    row["today_complete"] = int(complete)
    s = setup(n, hard_in, [c for _, c in soft_in])
    row["root_conflict"] = int(s is None)
    if s is None:
        return row
    prop, root, free, cons = s["prop"], s["root"], s["free"], s["cons"]
    soft_occ = s["soft_occ"]
    row["root_assigned"], row["free"] = root, len(free)
    row["nosoft"] = sum(1 for v in free if not soft_occ.get(v) and not soft_occ.get(-v))
    for o in ORIENTS:
        cs = cons[o]
        kc = Counter(c.kind for c in cs)
        vc = Counter(c.void for c in cs if c.void)
        for k in ("fixed", "preference", "bound"):
            row[f"{o}_{k}"] = kc.get(k, 0)
        for k in ("count", "alo", "up", "failed"):
            row[f"{o}_void_{k}"] = vc.get(k, 0)
        esc = sorted(len(c.esc) for c in cs if c.kind != "fixed")
        row[f"{o}_esc_median"] = st.median(esc) if esc else ""
        row[f"{o}_esc_p90"] = esc[int(0.9 * (len(esc) - 1))] if esc else ""
        row[f"{o}_esc_max"] = esc[-1] if esc else ""
        row[f"{o}_terms_median"] = st.median([c.nterms() for c in cs if c.kind == "bound"] or [0])
        # a preference constraint whose hard clauses with -l are all binary, (-l v r), is the clause (l v -r ...)
        row[f"{o}_pref_clause"] = sum(1 for c in cs if c.kind == "preference" and not c.void
                                      and all(len(r) == 1 for r in c.esc))
        row[f"{o}_pref_acting"] = sum(1 for c in cs if c.kind == "preference" and not c.void)
    tc = cons["today"]
    row["today_rule"] = sum(1 for c in tc if c.kind == "bound" and c.nterms() > c.bound)
    row["today_rule_fixed"] = sum(1 for c in tc if c.kind == "fixed")
    # the dives
    active = {o: [c for c in cons[o] if c.kind != "fixed" and not c.void] for o in SETS}
    voids = {o: [c for c in cons[o] if c.void and c.void != "failed"] for o in ORIENTS}
    stats = {(o, f): [0, 0, 0, []] for o in SETS for f in FRACTIONS}  # reached, pruned, pruning constraints, ratios
    void_pruned = 0
    for k in range(dives):
        rng = random.Random(f"{row['instance']}:{k}")
        order = free[:]
        rng.shuffle(order)
        nxt = 0
        for v in order:
            if nxt == len(FRACTIONS):
                break
            if prop.val[v] != 0:
                continue
            pos = len(prop.trail)
            lit = v if rng.random() < 0.5 else -v
            if not (prop.assign(lit) and prop.propagate()):
                prop.backtrack(pos)
                if not (prop.assign(-lit) and prop.propagate()):
                    prop.backtrack(pos)
                    break
            done = (len(prop.trail) - root) / len(free)
            while nxt < len(FRACTIONS) and done >= FRACTIONS[nxt]:
                f = FRACTIONS[nxt]
                for o in SETS:
                    s = stats[(o, f)]
                    s[0] += 1
                    hit = 0
                    for c in active[o]:
                        p, r = prunes(c, prop.value)
                        if p:
                            hit += 1
                        elif r is not None:
                            s[3].append(r)
                    s[1] += hit > 0
                    s[2] += hit
                for o in ORIENTS:
                    void_pruned += sum(1 for c in voids[o] if prunes(c, prop.value)[0])
                nxt += 1
        prop.backtrack(root)
    for (o, f), (reached, pruned, hits, ratios) in stats.items():
        tag = f"{o}_{int(f * 100)}"
        row[f"{tag}_reached"], row[f"{tag}_pruned"], row[f"{tag}_hits"] = reached, pruned, hits
        row[f"{tag}_ratio_median"] = round(st.median(ratios), 3) if ratios else ""
    row["void_pruned"] = void_pruned
    return row


# ---------------------------------------------------------------------------------------------------------- driver
def do_run(a):
    jobs = [(f, p, a.dives) for f, p in instances(a.family or FAMILIES, a.limit)]
    rows = []
    with ProcessPoolExecutor(max_workers=a.jobs) as ex:
        for k, row in enumerate(ex.map(analyze, jobs, chunksize=1), 1):
            rows.append(row)
            if k % 25 == 0 or k == len(jobs):
                print(f"  {k}/{len(jobs)} instances", flush=True)
    fields = []
    for r in rows:
        fields += [k for k in r if k not in fields]
    out = Path(a.out) if a.out else CSV
    with open(out, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=fields)
        w.writeheader()
        w.writerows(rows)
    bad = sum(int(r.get("void_pruned", 0) or 0) for r in rows)
    inc = sum(1 for r in rows if not int(r["today_complete"]))
    print(f"{len(rows)} instances; {out}; void constraints that pruned (must be 0): {bad}; "
          f"incomplete dumps: {inc}; root conflicts: {sum(int(r['root_conflict']) for r in rows)}")
    return 1 if bad else 0


def do_report(a):
    rows = [r for r in csv.DictReader(open(a.out or CSV)) if r["root_conflict"] == "0"]
    fams = [f for f in FAMILIES if any(r["family"] == f for r in rows)]

    def tot(rr, k):
        return sum(float(r[k] or 0) for r in rr)

    print("(a) Variables whose constraint can act, as a share of all variables of the files\n")
    print("| family | instances | variables | today | " + " | ".join(f"Lemma 2.4', {LABEL[o]}" for o in ORIENTS) + " |")
    print("|---|---:|---:|---:|" + "---:|" * len(ORIENTS))
    for f in fams + ["all"]:
        rr = rows if f == "all" else [r for r in rows if r["family"] == f]
        n = tot(rr, "vars")
        tod = tot(rr, "today_constraint") + tot(rr, "today_negative")
        cells = []
        for o in ORIENTS:
            acting = sum(tot(rr, f"{o}_{k}") for k in ("fixed", "preference", "bound")) - \
                sum(tot(rr, f"{o}_void_{k}") for k in ("count", "alo", "up", "failed"))
            cells.append(f"{acting / n:.0%}")
        print(f"| {f} | {len(rr)} | {int(n)} | {tod / n:.0%} | " + " | ".join(cells) + " |")
    print("\n(b) Today, by reason (share of the variables)\n")
    print("| family | " + " | ".join(TODAY_KINDS) + " |")
    print("|---|" + "---:|" * len(TODAY_KINDS))
    for f in fams + ["all"]:
        rr = rows if f == "all" else [r for r in rows if r["family"] == f]
        n = tot(rr, "vars")
        print(f"| {f} | " + " | ".join(f"{tot(rr, 'today_' + k) / n:.0%}" for k in TODAY_KINDS) + " |")
    for o in ORIENTS:
        print(f"\n(c) Lemma 2.4', {LABEL[o]}: kinds and void ones (share of the variables free at the root)\n")
        cols = ["fixed", "preference", "bound", "void_count", "void_alo", "void_up", "void_failed"]
        print("| family | " + " | ".join(cols) + " | escapes, median of medians | escapes, max |")
        print("|---|" + "---:|" * (len(cols) + 2))
        for f in fams:
            rr = [r for r in rows if r["family"] == f]
            n = tot(rr, "free")
            meds = [float(r[f"{o}_esc_median"]) for r in rr if r[f"{o}_esc_median"] != ""]
            mx = max((int(r[f"{o}_esc_max"]) for r in rr if r[f"{o}_esc_max"] != ""), default=0)
            print(f"| {f} | " + " | ".join(f"{tot(rr, f'{o}_{k}') / n:.0%}" for k in cols)
                  + f" | {st.median(meds) if meds else '-'} | {mx} |")
    print("\n(e) Preference constraints that are clauses (all their hard clauses with -l binary), fork's orientation; "
          "variables in no soft clause\n")
    print("| family | preference, not void | of them clauses | free variables in no soft clause |")
    print("|---|---:|---:|---:|")
    for f in fams:
        rr = [r for r in rows if r["family"] == f]
        pa = tot(rr, "fork_pref_acting")
        print(f"| {f} | {int(pa)} | {tot(rr, 'fork_pref_clause') / pa:.0%} | {tot(rr, 'nosoft') / tot(rr, 'free'):.0%} |"
              if pa else f"| {f} | 0 | - | {tot(rr, 'nosoft') / tot(rr, 'free'):.0%} |")
    for frac in FRACTIONS:
        print(f"\n(d) Partial assignments pruned by some constraint, at {frac:.0%} of the free variables assigned "
              "(pooled over the dives)\n")
        print("| family | dives reaching it | today's rule | " + " | ".join(f"Lemma 2.4', {LABEL[o]}" for o in ORIENTS) + " |")
        print("|---|---:|---:|" + "---:|" * len(ORIENTS))
        for f in fams:
            rr = [r for r in rows if r["family"] == f]
            tag = int(frac * 100)
            reached = tot(rr, f"today_{tag}_reached")
            cells = [f"{tot(rr, f'{o}_{tag}_pruned') / reached:.0%}" if reached else "-" for o in SETS]
            print(f"| {f} | {int(reached)} | " + " | ".join(cells) + " |")
    print(f"\nvoid constraints that pruned (must be 0): {int(tot(rows, 'void_pruned'))}; "
          f"weighted instances: {int(tot(rows, 'weighted'))}; incomplete dumps: "
          f"{sum(1 for r in rows if r['today_complete'] == '0')}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("run")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--dives", type=int, default=10)
    p.add_argument("--limit", type=int, default=0, help="instances per family (0: all)")
    p.add_argument("--family", nargs="*")
    p.add_argument("--out")
    p = sub.add_parser("report")
    p.add_argument("--out")
    p = sub.add_parser("selftest")
    p.add_argument("--count", type=int, default=300)
    p.add_argument("--seed", type=int, default=1)
    a = ap.parse_args(argv[1:])
    if a.cmd == "selftest":
        return selftest(a.count, a.seed)
    return {"run": do_run, "report": do_report}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
