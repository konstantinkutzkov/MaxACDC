#!/usr/bin/env python3
"""C47, step 1 (23 Nov): the budget's measure against what the encoder writes. No solver runs.

    python3 -I tools/analysis/c47_measure.py check [--family F] [--limit N]   # the copy against the dumps
    python3 -I tools/analysis/c47_measure.py measures --family F [--progress]  # the budget under four measures
    python3 -I tools/analysis/c47_measure.py measures --family F --verify [--sample K] [--max-bytes B]
    python3 -I tools/analysis/c47_measure.py report
    python3 -I tools/analysis/c47_measure.py hardened   # set covering: the coverage clauses its constraints harden

The user, 23 Nov: "Yes, start C47's first step" (PLAN.md, C47). The input is the encoder output that C46's identity
check saved (results/raw/c46_check/identity/<family>/<file>.c46.txt): MaxACDC's and WMaxACDC's -acdc-encode-dump with
the default switches of C35's encoder check, on every file of the six families of C35's encoder check (560 files).
Each dump holds the formula the constraints are computed from (the hard and soft clauses of the encoder's last round),
each variable's constraint (kind, preferred literal, bound), the escapes left out, every clause written after the
inlining, and the encoder's counters.

This script is a copy of the encoder in Python (maxacdc/code/core/AcdcEncode.cc, encInit, encSelect, encInline,
encFlush): from the dumped formula it builds the constraints, selects them by the delay gate and the budget, writes
them and inlines the auxiliary variables. `check` compares, file by file, the constraints with the dump's lines, the
selection with the counters (budget_kept, budget_used, ...), and the clauses written with the dump's clauses, one by
one in order. Only then are the copy's numbers per constraint used: the budget's estimate, and the clauses and
literals that the constraint writes after the inlining (each clause belongs to one constraint, as the encoder's
owners of -acdc-use; the chains of shared escapes belong to none).

`measures` simulates the budget with four measures, at budgets 1 and 2: now (the estimate, against the formula's
clauses), clauses and literals written after the inlining (each against the formula's), and both. Each candidate is
sized alone (written alone and inlined, with the run's test of the clause ratio): the size it writes in the run,
except where escapes share a hard clause's chains. The budget then selects in its order with first fit, and the copy
writes the kept constraints together. On set covering's largest files two formulas (shortcut, shortcut_ns) and a
lower bound (lower_bound) avoid writing most candidates alone; --verify checks them against candidates written
alone. Rows go to results/c47_measures_<family>.csv, the default run's constraints by list and form to the .json.

C47 step 2 (23 Nov): the copy also follows the encoders' new switches, read from each dump's summary:
-acdc-budget-measure=1 (select_added: each candidate sized after the inlining, by formula_b0 and shortcut_ns or
written alone with its own test of the clause ratio, ordered by its literals, kept while the clauses and literals
it adds fit; a clause without auxiliary variables a kept constraint wrote already adds nothing; a constraint with
bound 0 and no escape is written in its inlined form, each clause once: write_direct) and -acdc-dedup (flush: each
identical clause written once). tools/analysis/c47_check.py compares the solvers' dumps with it.
"""
import argparse
import csv
import json
import math
import sys
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
SOLVER = HERE.parents[1]
RES = SOLVER / "results"
DUMPS = RES / "raw" / "c46_check" / "identity"
PLAIN_CAP = 1000000


def key(x):
    """The encoder's order of literals (MiniSat's toInt): variable first, the positive literal before the negative."""
    return 2 * (abs(x) - 1) + (x < 0)


def norm(lits):
    """encAddClause: sorted, repeated literals merged; None for a tautology."""
    s = sorted(set(lits), key=key)
    for a, b in zip(s, s[1:]):
        if a == -b:
            return None
    return s


def llround(x):
    r = math.floor(abs(x))
    if abs(x) - r >= 0.5:
        r += 1
    return r if x >= 0 else -r


# ------------------------------------------------------------------------------------------------------------ dumps
def parse(path, weighted):
    d = dict(vars=0, level0=[], hard=[], soft=[], sw=[], clauses=[], var={}, ns={}, dead={}, nsdead={}, gone=set(),
             kept=[], js=None)
    with open(path, "rb") as fh:
        for ln in fh:
            if ln.startswith(b"c acdc-encode "):
                d["js"] = json.loads(ln[len(b"c acdc-encode "):])
                continue
            if not ln.startswith(b"c acdc-enc "):
                continue
            f = ln.split()[2:]
            t = f[0]
            if t == b"clause":
                d["clauses"].append(tuple(int(x) for x in f[1:-1]))
            elif t == b"hard":
                d["hard"].append([int(x) for x in f[1:-1]])
            elif t == b"soft":
                if weighted:
                    d["sw"].append(int(f[1]))
                    d["soft"].append([int(x) for x in f[2:-1]])
                else:
                    d["soft"].append([int(x) for x in f[1:-1]])
            elif t == b"vars":
                d["vars"] = int(f[1])
            elif t == b"level0":
                d["level0"] = [int(x) for x in f[1:-1]]
            elif t in (b"var", b"ns"):
                v = int(f[1])
                if f[2] == b"gone":
                    d["gone"].add(v)
                    continue
                kind = f[2].decode()
                pref = int(f[4]) if len(f) > 4 else None
                bound = int(f[6]) if len(f) > 6 else None
                d[t.decode()][v] = (kind, pref, bound)
            elif t in (b"dead", b"nsdead"):
                d[t.decode()].setdefault(int(f[1]), []).append(tuple(int(x) for x in f[2:-1]))
            elif t == b"kept":
                d["kept"].append(tuple(x.decode() for x in f[1:]))
    return d


# ------------------------------------------------------------------------------------------------------ constraints
class Con:
    __slots__ = ("v", "pref", "bound", "lits", "conj", "disj", "esc", "ns", "kind", "est", "delay", "deg", "idx",
                 "w_cl", "w_lits", "form", "plan", "t_cl", "t_lits", "f0", "s0", "t_free")


def gcd(a, b):
    while b:
        a, b = b, a % b
    return a


def build(d, sw, weighted=False):
    """encInit's constraints of the last round, from the dumped formula (WMaxACDC's: with the soft clauses'
    weights, every unit weight 1 otherwise)."""
    n, H, S = d["vars"], d["hard"], d["soft"]
    Sw = d["sw"] if weighted else [1] * len(S)
    fixed = {abs(x) for x in d["level0"]}
    hocc, socc = {}, {}
    for i, h in enumerate(H):
        for x in h:
            hocc.setdefault(x, []).append(i)
    for i, s in enumerate(S):
        for x in s:
            socc.setdefault(x, []).append(i)
    d1, d2 = Counter(), Counter()
    for s, ws in zip(S, Sw):
        if len(s) == 1:
            d1[s[0]] += ws
        if len(s) == 2 or (len(s) > 2 and not sw["orient_short"]):
            for x in s:
                d2[x] += ws
    cs, ns, lines = [], [], {}
    for v in range(1, n + 1):
        if v in fixed or v in d["gone"]:
            continue
        g = d2[v] - d2[-v] + 2 * (d1[v] - d1[-v])
        pl = v if g >= 0 else -v
        for p in range(2 if sw["nonstrict"] else 1):
            nonstrict = p == 1
            tag = "ns" if nonstrict else "var"
            c = Con()
            c.v, c.ns, c.plan, c.form, c.f0, c.s0 = v, nonstrict, None, None, None, None
            c.pref = -pl if nonstrict else pl
            d1pos = dneg = 0
            w = {}
            c.conj, c.disj = [], []
            for i in socc.get(c.pref, ()):
                s = S[i]
                if len(s) == 1:
                    d1pos += Sw[i]
                elif len(s) == 2:
                    u = s[1] if s[0] == c.pref else s[0]
                    w[key(-u)] = w.get(key(-u), 0) + Sw[i]
                else:
                    c.conj.append(i)
            for i in socc.get(-c.pref, ()):
                s = S[i]
                dneg += Sw[i]
                if len(s) == 2:
                    e = s[1] if s[0] == -c.pref else s[0]
                    w[key(e)] = w.get(key(e), 0) + Sw[i]
                elif len(s) > 2:
                    c.disj.append(i)
            bound = dneg - d1pos - (0 if nonstrict else 1)
            for k in sorted(w):
                if k & 1 or (k ^ 1) not in w:
                    continue
                m = min(w[k], w[k ^ 1])
                w[k] -= m
                w[k ^ 1] -= m
                bound -= m
            c.lits = [((k >> 1) + 1 if not k & 1 else -((k >> 1) + 1), w[k]) for k in sorted(w) if w[k] > 0]
            c.bound = bound
            c.esc = list(hocc.get(-c.pref, ()))
            total = sum(Sw[i] for i in c.conj) + sum(Sw[i] for i in c.disj) + sum(x for _, x in c.lits)
            if bound >= 0 and total <= bound:
                lines[(tag, v)] = ("void_count", None, None)
                continue
            dead = d["nsdead" if nonstrict else "dead"].get(v, [])
            if dead:
                dset = Counter(dead)
                keep = []
                for i in c.esc:
                    t = tuple(H[i])
                    if dset[t] > 0:
                        dset[t] -= 1
                    else:
                        keep.append(i)
                c.esc = keep
            if bound < 0 and not c.esc:
                raise RuntimeError(f"a fixed literal in the last round: {tag} {v}")
            kind = "counting" if bound >= 0 else "preference"
            if c.esc:
                binr = {key(H[i][1] if H[i][0] == -c.pref else H[i][0]) for i in c.esc if len(H[i]) == 2}
                alo = False
                if binr:
                    for i in hocc.get(c.pref, ()):
                        if len(H[i]) >= 2 and all(q == c.pref or key(-q) in binr for q in H[i]):
                            alo = True
                            break
                if alo:
                    lines[(tag, v)] = ("void_alo", None, None)
                    continue
            c.kind = kind
            lines[(tag, v)] = (kind, c.pref, bound)
            (ns if nonstrict else cs).append(c)
    return cs, ns, lines


# ------------------------------------------------------------------------------------------------------------ forms
def plain_count(w, b, cap):
    cnt = [0] * (b + 1)
    cnt[0] = 1
    total = 0
    for x in w:
        for s in range(max(0, b - x + 1), b + 1):
            total = min(cap + 1, total + cnt[s])
        for s in range(b, x - 1, -1):
            cnt[s] = min(cap + 1, cnt[s] + cnt[s - x])
    return total


def gte_count(w, K):
    """encGteNode at the root, with the guard clause: (clauses, auxiliary variables)."""
    ncl, naux = 1, 0

    def node(lo, hi, root):
        nonlocal ncl, naux
        if hi - lo == 1:
            return {min(w[lo], K)}
        mid = (lo + hi) // 2
        A, C = node(lo, mid, False), node(mid, hi, False)
        out = set()
        for a in [0] + sorted(A):
            for c in [0] + sorted(C):
                if a == 0 and c == 0:
                    continue
                val = min(a + c, K)
                if root and val < K:
                    continue
                if val not in out:
                    naux += 1
                    out.add(val)
                ncl += 1
        return out

    node(0, len(w), True)
    return ncl, naux


def choose_form(w, b):
    """encChooseForm: (form, size) with form 0 plain, 1 sequential counter, 2 totalizer."""
    unit = all(x == 1 for x in w)
    nin = len(w)
    plain = plain_count(w, b, PLAIN_CAP)
    gcl, gaux = gte_count(w, b + 1)
    seq_ok = unit and b >= 1
    scl = 2 * nin * b + nin - 3 * b - 1 if seq_ok else 0
    saux = b * (nin - 1) if seq_ok else 0
    form, size = 2, gcl + gaux
    if seq_ok and scl + saux < size:
        form, size = 1, scl + saux
    if plain <= PLAIN_CAP and plain <= size:
        form, size = 0, plain
    return form, size


GTE_CAP = 1000000


def plain_count_w(w, b, cap):
    """WMaxACDC's encPlainCount: the table when it is small, else the sets counted by enumeration."""
    if b < 0:
        return 0
    if b < 2000000 and (b + 1) * len(w) <= 2000000:
        return plain_count(w, b, cap)
    return covers(w, b, cap, keep=False)


def gte_count_w(w, K, cap):
    """WMaxACDC's encGteNode at the root with the guard clause: (ok, clauses, variables); not ok past cap."""
    st = [1, 0]

    class Over(Exception):
        pass

    def node(lo, hi, root):
        if hi - lo == 1:
            return {min(w[lo], K)}
        mid = (lo + hi) // 2
        A = node(lo, mid, False)
        C = node(mid, hi, False)
        out = set()
        for a in [0] + sorted(A):
            for c in [0] + sorted(C):
                if a == 0 and c == 0:
                    continue
                val = min(a + c, K)
                if root and val < K:
                    continue
                if val not in out:
                    st[1] += 1
                    out.add(val)
                st[0] += 1
                if st[0] + st[1] > cap:
                    raise Over
        return out

    try:
        node(0, len(w), True)
    except Over:
        return False, st[0], st[1]
    return True, st[0], st[1]


class Plan:
    __slots__ = ("form", "size", "keep", "cut", "gd", "b", "order")


def plan_w(c, Sw, sw):
    """encPlan: the form of a weighted counting constraint, its size, and the terms kept (the cut)."""
    if c.plan is not None:
        return c.plan
    wt = [x for _, x in c.lits] + [Sw[i] for i in c.conj] + [Sw[i] for i in c.disj]
    n = len(wt)
    order = sorted(range(n), key=lambda i: -wt[i])  # stable

    def heaviest(k):
        gd = 0
        for i in range(k):
            gd = gcd(gd, wt[order[i]])
        if gd <= 0:
            gd = 1
        return [wt[order[i]] // gd for i in range(k)], gd, c.bound // gd

    P = Plan()
    P.order, P.cut = order, False
    wd, gd, b = heaviest(n)
    equal = all(x == 1 for x in wd)
    table = b < 2000000 and (b + 1) * n <= 2000000
    if table or equal or n <= sw["max_terms"]:
        plain = plain_count_w(wd, b, PLAIN_CAP)
        ok, gcl, gaux = gte_count_w(wd, b + 1, GTE_CAP)
        seq_ok = equal and b >= 1
        scl = 2 * n * b + n - 3 * b - 1 if seq_ok else 0
        saux = b * (n - 1) if seq_ok else 0
        form, size = (2, gcl + gaux) if ok else (-1, 2 ** 64 - 1)
        if seq_ok and scl + saux < size:
            form, size = 1, scl + saux
        if plain <= PLAIN_CAP and plain <= size:
            form, size = 0, plain
        if form >= 0:
            P.form, P.size, P.keep, P.gd, P.b = form, size, n, gd, b
            c.plan = P
            return P
    k = min(n, sw["max_terms"])
    while True:
        wd, gd, b = heaviest(k)
        sets = plain_count_w(wd, b, sw["max_sets"])
        if sets <= sw["max_sets"] or k <= 1:
            break
        k -= 1
    P.form, P.size, P.keep, P.cut, P.gd, P.b = 0, sets, k, k < n, gd, b
    c.plan = P
    return P


def covers(w, b, cap, keep=True):
    """encCovers: the minimal sets of terms (indices) whose weight exceeds b, in the encoder's order."""
    n = len(w)
    suffix = [0] * (n + 1)
    for i in range(n - 1, -1, -1):
        suffix[i] = suffix[i + 1] + w[i]
    out, chosen, count = [], [], [0]

    def rec(frm, s):
        for j in range(frm, n):
            if count[0] > cap:
                return
            if s + suffix[j] <= b:
                return
            chosen.append(j)
            if s + w[j] > b:
                count[0] += 1
                if keep and count[0] <= cap:
                    out.append(list(chosen))
            else:
                rec(j + 1, s + w[j])
            chosen.pop()

    rec(0, 0)
    return out if keep else count[0]


# ----------------------------------------------------------------------------------------------------------- select
def estimate(c, H, S, wctx=None):
    esc = sum(len(H[i]) for i in c.esc if len(H[i]) >= 3)
    if c.bound < 0:
        return 1 + esc
    if wctx is not None:
        Sw, sw = wctx
        P = plan_w(c, Sw, sw)
        L, Cn = len(c.lits), len(c.conj)
        terms = 0
        for i in range(P.keep):
            t = P.order[i]
            if t < L:
                continue
            terms += 2 if t < L + Cn else 1 + (len(S[c.disj[t - L - Cn]]) - 1)
        return P.size + terms + esc
    terms = 2 * len(c.conj) + sum(1 + (len(S[i]) - 1) for i in c.disj)
    w = [x for _, x in c.lits] + [1] * (len(c.conj) + len(c.disj))
    gd = 0
    for x in w:
        gd = gcd(gd, x)
    w = sorted((x // gd for x in w), reverse=True)
    c.f0, c.s0 = choose_form(w, c.bound // gd)
    return c.s0 + terms + esc


def delay(c, wctx=None):
    if c.bound < 0:
        return len(c.esc)
    if wctx is not None and not wctx[1]["delay_maxacdc"]:
        Sw = wctx[0]
        w = sorted([x for _, x in c.lits] + [Sw[i] for i in c.conj] + [Sw[i] for i in c.disj], reverse=True)
        s = 0
        for k, x in enumerate(w):
            s += x
            if s > c.bound:
                return k + 1 + len(c.esc)
        return 2 ** 63 - 1
    if wctx is not None:
        gd = 0
        for _, x in c.lits:
            gd = gcd(gd, x)
        if c.conj or c.disj:
            gd = gcd(gd, 1)
        if gd <= 0:
            gd = 1
        return c.bound // gd + 1 + len(c.esc)
    gd = 0
    for _, x in c.lits:
        gd = gcd(gd, x)
    if c.conj or c.disj:
        gd = gcd(gd, 1)
    return c.bound // gd + 1 + len(c.esc)


def degree_keys(cs, H, S, sw):
    if sw["order_degree"] == 0:
        return [0] * len(cs)
    hdeg = {}
    any_ = False
    for h in H:
        if len(h) in (2, 3):
            any_ = True
            for x in h:
                hdeg[abs(x)] = hdeg.get(abs(x), 0.0) + 1.0 / (len(h) - 1)
    if not any_:
        return [0] * len(cs)
    out = []
    for c in cs:
        s, k = 0.0, 0
        for x in [c.pref] + [y for y, _ in c.lits]:
            s += hdeg.get(abs(x), 0.0)
            k += 1
        for i in c.conj:
            for x in S[i]:
                if x != c.pref:
                    s += hdeg.get(abs(x), 0.0)
                    k += 1
        for i in c.disj:
            for x in S[i]:
                if x != -c.pref:
                    s += hdeg.get(abs(x), 0.0)
                    k += 1
        v = llround(1000.0 * s / k)
        out.append(-v if sw["order_degree"] > 0 else v)
    return out


def select(cs, H, S, sw, budget, measure=None, wctx=None):
    """encSelect: (kept constraints in their order, counters). measure(c) replaces the estimate if given."""
    gate_on = not (sw["gate_hard_only"] and not H)
    bound = sw["max_delay"] if gate_on else -1
    deg = degree_keys(cs, H, S, sw)
    order, gate_dropped = [], 0
    for i, c in enumerate(cs):
        c.delay = delay(c, wctx)
        if bound >= 0 and c.delay > bound:
            gate_dropped += 1
            c.est = None
            continue
        c.est = estimate(c, H, S, wctx)
        c.deg = deg[i]
        m = c.est if measure is None else measure(c)
        order.append(((c.delay if sw["order_delay"] and gate_on else 0), deg[i], m, i))
    order.sort()
    cap = budget * (len(H) + len(S)) if measure is None else None
    used, keep, dropped = 0, set(), 0
    for o in order:
        i = o[3]
        if budget > 0 and measure is None and used + o[2] > cap:
            dropped += 1
            continue
        keep.add(i)
        used += o[2]
    kept = [c for i, c in enumerate(cs) if i in keep]
    return kept, dict(kept=len(kept), dropped=dropped, used=used, gate_dropped=gate_dropped)


# ------------------------------------------------------------------------------------------------------------ write
class Writer:
    """encInit's buffer: the clauses, their owners and the auxiliary variables (numbered n + 1, ...)."""

    def __init__(self, n):
        self.n = n
        self.cl, self.owner, self.kind = [], [], []
        self.cur = -1

    def aux(self, kind):
        self.kind.append(kind)
        return self.n + len(self.kind)

    def add(self, lits):
        s = norm(lits)
        if s is None:
            return
        self.cl.append(s)
        self.owner.append(self.cur)


def write(cs, H, S, n, counters, wctx=None, direct=False):
    """encInit's writer for the kept constraints cs (Lemma 2.4''s, then the non-strict ones). direct (C47 step 2,
    -acdc-budget-measure=1): a counting constraint with bound 0 after the gcd and no escape is written in its
    inlined form (formula_b0), and a clause that such a constraint has already written is not written again."""
    W = Writer(n)
    W.kept = []
    W.seen = set() if direct else None
    # the escapes from hard clauses of three or more literals: pairs, or the clause's shared chains
    pos = {}
    for ci, c in enumerate(cs):
        for i in c.esc:
            if len(H[i]) >= 3:
                p = H[i].index(-c.pref)
                pos.setdefault(i, []).append((p, ci))
    esc_lit = {}
    for i in sorted(pos):
        h = H[i]
        m = len(h)
        P = sorted(pos[i])
        lo, hi = P[0][0], P[-1][0]
        pair_cost = len(P) * m
        pre, suf = max(0, hi - 1), max(0, m - 2 - lo)
        chain_cost = 3 * (pre + suf) + len(P) + sum((p >= 1) + (p <= m - 2) for p, _ in P)
        if pair_cost <= chain_cost:
            counters["esc_clauses_pair"] += 1
            for p, ci in P:
                W.cur = ci
                u = W.aux("e")
                counters["esc_aux"] += 1
                for j in range(m):
                    if j != p:
                        W.add([-u, -h[j]])
                esc_lit[(i, p)] = u
        else:
            counters["esc_clauses_chain"] += 1
            W.cur = -1
            Pre, Suf = [None] * m, [None] * m
            Pre[0] = h[0]
            for j in range(1, hi):
                Pre[j] = W.aux("c")
                counters["esc_aux"] += 1
                W.add([-h[j], Pre[j]])
                W.add([-Pre[j - 1], Pre[j]])
            Suf[m - 1] = h[m - 1]
            for j in range(m - 2, lo, -1):
                Suf[j] = W.aux("c")
                counters["esc_aux"] += 1
                W.add([-h[j], Suf[j]])
                W.add([-Suf[j + 1], Suf[j]])
            for p, ci in P:
                W.cur = ci
                u = W.aux("e")
                counters["esc_aux"] += 1
                if p >= 1:
                    W.add([-u, -Pre[p - 1]])
                if p <= m - 2:
                    W.add([-u, -Suf[p + 1]])
                esc_lit[(i, p)] = u
    for ci, c in enumerate(cs):
        W.cur = ci
        G = [c.pref]
        for i in c.esc:
            h = H[i]
            if len(h) == 2:
                G.append(-(h[1] if h[0] == -c.pref else h[0]))
            else:
                G.append(esc_lit[(i, h.index(-c.pref))])
        tag = "ns" if c.ns else "var"
        if c.bound < 0:
            counters["one_clause"] += 1
            c.form = "one"
            W.kept.append((tag, str(abs(c.pref)), "one", "0", "0"))
            W.add(G)
            continue
        counters["counting"] += 1
        if wctx is not None:
            write_counting_w(W, c, G, S, counters, wctx, tag)
            continue
        if W.seen is not None and write_direct(W, c, S, counters, None):
            continue
        inp = list(c.lits)
        for i in c.conj:
            t = W.aux("t")
            counters["term_aux"] += 1
            W.add([t] + [x for x in S[i] if x != c.pref])
            inp.append((t, 1))
        for i in c.disj:
            t = W.aux("t")
            counters["term_aux"] += 1
            for e in S[i]:
                if e != -c.pref:
                    W.add([-e, t])
            inp.append((t, 1))
        gd = 0
        for _, x in inp:
            gd = gcd(gd, x)
        inp = [(l, x // gd) for l, x in inp]
        b = c.bound // gd
        inp.sort(key=lambda t: -t[1])  # stable, as std::stable_sort
        wd = [x for _, x in inp]
        nin = len(inp)
        form = choose_form(wd, b)[0]
        if form == 0:
            counters["form_plain"] += 1
            c.form = "plain"
            for st in covers(wd, b, PLAIN_CAP):
                W.add(G + [-inp[j][0] for j in st])
        elif form == 1:
            counters["form_seq"] += 1
            c.form = "seq"
            k = b
            s = [[None] * (k + 1) for _ in range(nin - 1)]
            for i in range(nin - 1):
                for j in range(1, k + 1):
                    s[i][j] = W.aux("k")
            xs = [l for l, _ in inp]

            def cl(lits, guard):
                W.add(list(lits) + (G if guard else []))

            cl([-xs[0], s[0][1]], False)
            for j in range(2, k + 1):
                cl([-s[0][j]], False)
            for i in range(1, nin - 1):
                cl([-xs[i], s[i][1]], False)
                cl([-s[i - 1][1], s[i][1]], False)
                for j in range(2, k + 1):
                    cl([-xs[i], -s[i - 1][j - 1], s[i][j]], False)
                    cl([-s[i - 1][j], s[i][j]], False)
                cl([-xs[i], -s[i - 1][k]], True)
            cl([-xs[nin - 1], -s[nin - 2][k]], True)
        else:
            counters["form_gte"] += 1
            c.form = "gte"
            K = b + 1

            def node(lo, hi, root):
                if hi - lo == 1:
                    return {min(inp[lo][1], K): inp[lo][0]}
                mid = (lo + hi) // 2
                A, C = node(lo, mid, False), node(mid, hi, False)
                out = {}
                av = [(0, None)] + sorted(A.items())
                cv = [(0, None)] + sorted(C.items())
                for a in av:
                    for cc in cv:
                        if a[0] == 0 and cc[0] == 0:
                            continue
                        val = min(a[0] + cc[0], K)
                        if root and val < K:
                            continue
                        if val not in out:
                            out[val] = W.aux("k")
                        ps = []
                        if a[0]:
                            ps.append(-a[1])
                        if cc[0]:
                            ps.append(-cc[1])
                        ps.append(out[val])
                        W.add(ps)
                return out

            root = node(0, nin, True)
            W.add(G + [-root[K]])
    W.cur = -1
    return W


def write_direct(W, c, S, counters, wctx):
    """C47 step 2: a constraint with bound 0 after the gcd and no escape, written in its inlined form, each clause
    unless a constraint written so (W.seen) has written it already (dup_skipped); False if c is not such."""
    f = formula_b0(c, S, wctx)
    if f is None:
        return False
    counters["form_plain"] += 1
    c.form = "plain"
    for x in f[2]:
        t = tuple(norm(x))
        if t in W.seen:
            counters["dup_skipped"] += 1
            continue
        W.seen.add(t)
        W.add(list(t))
    return True


def write_counting_w(W, c, G, S, counters, wctx, tag):
    """WMaxACDC's writer of a counting constraint: the kept terms of encPlan, then the chosen form."""
    Sw, sw = wctx
    P = plan_w(c, Sw, sw)
    if P.cut:
        counters["cut"] += 1
    L, Cn = len(c.lits), len(c.conj)
    nT = L + Cn + len(c.disj)
    c.form = ("plain", "seq", "gte")[P.form]
    W.kept.append((tag, str(abs(c.pref)), c.form, str(P.keep), str(nT)))
    if W.seen is not None and write_direct(W, c, S, counters, wctx):
        return
    kept = [0] * nT
    for i in range(P.keep):
        kept[P.order[i]] = 1
    term_lit, term_w = [None] * nT, [0] * nT
    for i, (l, x) in enumerate(c.lits):
        term_lit[i], term_w[i] = l, x
    for i, si in enumerate(c.conj):
        term_w[L + i] = Sw[si]
        if not kept[L + i]:
            continue
        t = W.aux("t")
        counters["term_aux"] += 1
        W.add([t] + [x for x in S[si] if x != c.pref])
        term_lit[L + i] = t
    for i in range(L + Cn, nT):
        si = c.disj[i - L - Cn]
        term_w[i] = Sw[si]
        if not kept[i]:
            continue
        t = W.aux("t")
        counters["term_aux"] += 1
        for e in S[si]:
            if e != -c.pref:
                W.add([-e, t])
        term_lit[i] = t
    inp = [(term_lit[P.order[i]], term_w[P.order[i]] // P.gd) for i in range(P.keep)]
    b = P.b
    nin = len(inp)
    if P.form == 0:
        counters["form_plain"] += 1
        wd = [x for _, x in inp]
        for st in covers(wd, b, sw["max_sets"] if P.cut else PLAIN_CAP):
            W.add(G + [-inp[j][0] for j in st])
    elif P.form == 1:
        counters["form_seq"] += 1
        k = b
        s = [[None] * (k + 1) for _ in range(nin - 1)]
        for i in range(nin - 1):
            for j in range(1, k + 1):
                s[i][j] = W.aux("k")
        xs = [l for l, _ in inp]

        def cl(lits, guard):
            W.add(list(lits) + (G if guard else []))

        cl([-xs[0], s[0][1]], False)
        for j in range(2, k + 1):
            cl([-s[0][j]], False)
        for i in range(1, nin - 1):
            cl([-xs[i], s[i][1]], False)
            cl([-s[i - 1][1], s[i][1]], False)
            for j in range(2, k + 1):
                cl([-xs[i], -s[i - 1][j - 1], s[i][j]], False)
                cl([-s[i - 1][j], s[i][j]], False)
            cl([-xs[i], -s[i - 1][k]], True)
        cl([-xs[nin - 1], -s[nin - 2][k]], True)
    else:
        counters["form_gte"] += 1
        K = b + 1

        def node(lo, hi, root):
            if hi - lo == 1:
                return {min(inp[lo][1], K): inp[lo][0]}
            mid = (lo + hi) // 2
            A, C = node(lo, mid, False), node(mid, hi, False)
            out = {}
            for a in [(0, None)] + sorted(A.items()):
                for cc in [(0, None)] + sorted(C.items()):
                    if a[0] == 0 and cc[0] == 0:
                        continue
                    val = min(a[0] + cc[0], K)
                    if root and val < K:
                        continue
                    if val not in out:
                        out[val] = W.aux("k")
                    ps = []
                    if a[0]:
                        ps.append(-a[1])
                    if cc[0]:
                        ps.append(-cc[1])
                    ps.append(out[val])
                    W.add(ps)
            return out

        root = node(0, nin, True)
        W.add(G + [-root[K]])


def inline(W, other_clauses, other_vars, counters, weighted=False, limited=None):
    """encInline: the auxiliary variables that MaxCDCL's elimination would remove, written out (in place)."""
    A = len(W.kind)
    gone = [0] * A
    if A == 0:
        return gone
    lo = W.n + 1
    cl, owner = W.cl, W.owner
    dead = [0] * len(cl)
    occ = [[] for _ in range(2 * A)]
    nocc = [0] * (2 * A)

    def oidx(x):
        return 2 * (abs(x) - lo) + (x < 0)

    live = 0

    def attach(c):
        nonlocal live
        for x in cl[c]:
            if abs(x) >= lo:
                o = oidx(x)
                occ[o].append(c)
                nocc[o] += 1
        live += 1

    def kill(c):
        nonlocal live
        dead[c] = 1
        for x in cl[c]:
            if abs(x) >= lo:
                nocc[oidx(x)] -= 1
        live -= 1

    for c in range(len(cl)):
        attach(c)

    def collect(o):
        L = [c for c in occ[o] if not dead[c]]
        occ[o] = L
        return list(L)

    if limited is not None:
        pass
    elif weighted:  # WMaxCDCL's test, clause_limit and candidates
        limited = other_clauses + live > 20 * (other_vars + A)
    else:
        limited = (other_vars + A) > 0 and (other_clauses + live) // (other_vars + A) > 20
    W.limited = limited
    for r in range(1 if limited else 3):
        grow = (-2, 0, 2)[r]
        cand = [k for k in range(A) if not gone[k] and (nocc[2 * k] > 0 or nocc[2 * k + 1] > 0)
                and (weighted or nocc[2 * k] < 50 or nocc[2 * k + 1] < 50)]
        for k in cand:
            P, N = collect(2 * k), collect(2 * k + 1)
            x = lo + k
            total = sum(len(cl[c]) for c in P) + sum(len(cl[c]) for c in N)
            limit = len(P) + len(N) + grow
            size_limit = 20 if (weighted or (len(P) > 1 and len(N) > 1)) else 200
            keep = False
            res, res_owner = [], []
            for ps in (0, 1):
                if keep:
                    break
                cnt = res_lits = 0
                for cp in P:
                    mark = {y for y in cl[cp] if abs(y) != x}
                    for cn in N:
                        sz = len(cl[cp]) - 1
                        taut = False
                        for y in cl[cn]:
                            if abs(y) == x:
                                continue
                            if -y in mark:
                                taut = True
                                break
                            if y not in mark:
                                sz += 1
                        if taut:
                            continue
                        if ps == 0:
                            if grow < 0:
                                cnt += 1
                                res_lits += sz
                                if res_lits > total:
                                    keep = True
                            else:
                                cnt += 1
                                if cnt > limit or sz > size_limit:
                                    keep = True
                            if keep:
                                break
                        else:
                            rr = [y for y in cl[cp] if abs(y) != x] + [y for y in cl[cn] if abs(y) != x and y not in mark]
                            res.append(sorted(rr, key=key))
                            res_owner.append(owner[cp] if owner[cp] >= 0 else owner[cn])
                    if keep:
                        break
            if keep:
                continue
            for c in P:
                kill(c)
            for c in N:
                kill(c)
            for rc, ow in zip(res, res_owner):
                cl.append(rc)
                owner.append(ow)
                dead.append(0)
                attach(len(cl) - 1)
            gone[k] = 1
            counters[{"e": "inline_esc", "c": "inline_chain", "t": "inline_term"}.get(W.kind[k], "inline_counter")] += 1
    W.dead = dead
    return gone


def flush(W, gone, dedup=False, counters=None):
    """encFlush: the kept auxiliary variables renumbered in order; the clauses written, with their owners. With
    dedup (C47 step 2, -acdc-dedup) a clause identical to one written before is skipped (compared in the buffer's
    numbering, which the renumbering keeps in order)."""
    real, nxt = {}, W.n + 1
    for k in range(len(W.kind)):
        if not gone[k]:
            real[W.n + 1 + k] = nxt
            nxt += 1
    out, owners = [], []
    dead = getattr(W, "dead", [0] * len(W.cl))
    seen = set()
    for c, lits in enumerate(W.cl):
        if dead[c]:
            continue
        if dedup:
            t = tuple(lits)
            if t in seen:
                counters["dup_skipped"] += 1
                continue
            seen.add(t)
        out.append(tuple(x if abs(x) <= W.n else (real[abs(x)] if x > 0 else -real[abs(x)]) for x in lits))
        owners.append(W.owner[c])
    return out, owners, nxt - W.n - 1


# ------------------------------------------------------------------------------------------------------------- run
def switches(js):
    return dict(measure=js.get("measure", 0), dedup=js.get("dedup", 0),
                orient_short=js.get("orient_short", 0), nonstrict=js.get("nonstrict", 0),
                max_delay=js.get("max_delay", -1), order_delay=js.get("order_delay", 0),
                order_degree=js.get("order_degree", 0), gate_hard_only=1, budget=js.get("budget", 0.0),
                ns_budget=js.get("ns_budget", 0.0), delay_maxacdc=js.get("delay_maxacdc", 0),
                max_terms=js.get("max_terms", 12), max_sets=js.get("max_sets", 100000))


def encode(d, sw, cs, ns, weighted=False, select_fn=None):
    """Select, write, inline and flush; the counters and the written clauses with their owners."""
    H, S, n = d["hard"], d["soft"], d["vars"]
    wctx = (d["sw"], sw) if weighted else None
    cnt = Counter()
    if select_fn is None and sw["measure"] == 1:  # C47 step 2: what a constraint adds, both lists sharing it
        written = set()
        select_fn = lambda lst, is_ns: select_added(lst, d, sw, sw["ns_budget" if is_ns else "budget"], wctx,  # noqa: E731
                                                    weighted, written, cnt)
    kept, a = select(cs, H, S, sw, sw["budget"], wctx=wctx) if select_fn is None else select_fn(cs, False)
    cnt.update(budget_kept=a["kept"], budget_dropped=a["dropped"], budget_used=a["used"], gate_dropped=a["gate_dropped"],
               budget_used_lits=a.get("used_lits", 0))
    nkept = []
    if sw["nonstrict"]:
        nkept, b = select(ns, H, S, sw, sw["ns_budget"], wctx=wctx) if select_fn is None else select_fn(ns, True)
        cnt.update(ns_built=len(ns), ns_kept=b["kept"], ns_dropped=b["dropped"], ns_used=b["used"],
                   ns_gate_dropped=b["gate_dropped"], ns_used_lits=b.get("used_lits", 0))
    allc = kept + nkept
    W = write(allc, H, S, n, cnt, wctx, direct=sw["measure"] == 1)
    gone = inline(W, *other(d, weighted), cnt, weighted)
    out, owners, naux = flush(W, gone, sw["dedup"], cnt)
    cnt["aux"] = naux
    cnt["clauses"] = len(out)
    cnt["literals"] = sum(len(c) for c in out)
    for ci, c in enumerate(allc):
        c.idx = ci
        c.w_cl = c.w_lits = 0
    for c, ow in zip(out, owners):
        if ow >= 0:
            allc[ow].w_cl += 1
            allc[ow].w_lits += len(c)
    cnt["kept_lines"] = W.kept
    cnt["limited"] = int(W.limited) if len(W.kind) else 0
    return cnt, out, allc


def other(d, weighted):
    """encInline's counts of the formula's other clauses and variables (MaxCDCL's or WMaxCDCL's ratio)."""
    S, n = d["soft"], d["vars"]
    if weighted:  # k + 1 clauses and a soft literal for each soft clause of k >= 2 literals
        return len(d["hard"]) + sum(len(s) + 1 for s in S if len(s) >= 2), n + sum(1 for s in S if len(s) >= 2)
    soft_long = sum(1 for s in S if len(s) >= 2)
    return len(d["hard"]) + soft_long, n + soft_long


CHECK_KEYS = ["budget_kept", "budget_dropped", "budget_used", "gate_dropped", "ns_built", "ns_kept", "ns_dropped",
              "ns_used", "ns_gate_dropped", "one_clause", "counting", "form_plain", "form_seq", "form_gte", "term_aux",
              "esc_aux", "esc_clauses_pair", "esc_clauses_chain", "inline_term", "inline_esc", "inline_chain",
              "inline_counter", "aux", "clauses", "literals"]
NEW_KEYS = ["budget_used_lits", "ns_used_lits", "dup_skipped", "sized_alone", "sized_formula", "too_big"]  # C47 step 2


def check_file(path):
    weighted = path.parent.name.endswith("_wt")
    d = parse(path, weighted)
    js = d["js"]
    sw = switches(js)
    cs, ns, lines = build(d, sw, weighted)
    bad = []
    for tag in ("var", "ns"):
        for v, entry in d[tag].items():
            if lines.get((tag, v)) != entry:
                bad.append(f"{tag} {v}: dump {entry}, copy {lines.get((tag, v))}")
    for k in lines:
        if k[1] not in d[k[0]]:
            bad.append(f"{k}: not in the dump")
    if bad:
        return dict(file=path.name, family=path.parent.name, status="constraints differ", detail=bad[:5])
    cnt, out, allc = encode(d, sw, cs, ns, weighted)
    keys = CHECK_KEYS + (["cut"] if weighted else []) + [k for k in NEW_KEYS if k in js]
    diff = [f"{k}: dump {js.get(k)}, copy {cnt.get(k, 0)}" for k in keys if js.get(k, 0) != cnt.get(k, 0)]
    if weighted and cnt["kept_lines"] != d["kept"]:
        diff.append("kept lines differ")
    if out != d["clauses"]:
        first = next((i for i, (a, b) in enumerate(zip(out, d["clauses"])) if a != b), min(len(out), len(d["clauses"])))
        diff.append(f"clauses differ from clause {first} ({len(out)} copy, {len(d['clauses'])} dump)")
    return dict(file=path.name, family=path.parent.name, status="same" if not diff else "differs", detail=diff[:6])


# --------------------------------------------------------------------------------------------------------- measures
MEASURES = {  # name -> (values of a candidate, the first one ordering; the caps as multiples of the formula's size)
    "now": (lambda c: (c.est,), ("clauses",)),
    "clauses": (lambda c: (c.t_cl,), ("clauses",)),
    "literals": (lambda c: (c.t_lits,), ("literals",)),
    "both": (lambda c: (c.t_lits, c.t_cl), ("literals", "clauses")),
}


def shortcut(c, S, weighted):
    """The size written alone of an unweighted counting constraint with bound 0 and no escape, by formula
    (clauses, literals), or None. Its plain form has one clause (l, -t) per term t, so each term variable has one
    negative occurrence and is inlined in round 1 (grow -2): (l, D) for [D = 0], the |E| clauses (l, -e) for
    [E = 1]; a one-literal term writes (l, -u). Checked against the trials (measures --verify)."""
    if weighted or c.esc or c.bound != 0 or c.f0 != 0:
        return None
    if any(x != 1 for _, x in c.lits):
        return None
    cl = len(c.lits) + len(c.conj) + sum(len(S[i]) - 1 for i in c.disj)
    lits = 2 * len(c.lits) + sum(len(S[i]) for i in c.conj) + 2 * sum(len(S[i]) - 1 for i in c.disj)
    return cl, lits


def shortcut_ns(c, S, shape, limited):
    """The size written alone, by formula, of a non-strict constraint of set covering's shape with n >= 23 terms
    (n < 199 or n > 201), or None: one plain clause C0 = (l, -terms), the terms [E = 1] and one-literal ones, no
    escape. Round 1 inlines none (each t_j would give |E_j| resolvents of n or n + 1 literals, more than its
    2 |E_j| + n + 1). Round 2 inlines t_1, the first term made, when its |E_1| resolvents (C0 with -e in place of
    -t_1: n + 1 literals, n if -e is already in C0) have at most 200 literals; then every other t_j has |E_1| >= 2
    negative clauses, so clause_limit 20 applies, and its first resolvent has n - 1 >= 22 literals: kept, also in
    round 3. Without rounds 2 and 3 (the clause ratio's test) or with n > 201, none is inlined. Checked against
    the trials (measures --verify)."""
    if not shape or c.esc or c.conj or not c.disj or c.f0 != 0 or c.s0 != 1 or c.bound < 0:
        return None
    if any(x != 1 for _, x in c.lits):
        return None
    n = len(c.lits) + len(c.disj)
    if c.bound != n - 1 or n < 23 or 199 <= n <= 201:
        return None
    rest = sum(len(S[i]) - 1 for i in c.disj)
    if limited or n > 201:
        return 1 + rest, (1 + n) + 2 * rest
    one = {x for x, _ in c.lits}
    first = [x for x in S[c.disj[0]] if x != -c.pref]
    lits1 = sum(n + 1 - (1 if e in one else 0) for e in first)
    return rest, lits1 + 2 * (rest - len(first))


def lower_bound(c, S, shape):
    """A lower bound on the clauses written alone (and literals: 2 per clause), or (0, 0). Only for set covering's
    shape (no hard clause, long soft clauses all positive, soft units all negative), where no resolvent of a
    constraint's clauses is a tautology: an unweighted plain form without escapes then writes at least its
    minimal sets plus, for each [E = 1], |E| - 1 clauses (each inlined term variable has one or |E| positive
    clauses and q >= 1 negative ones, replaced by their p * q >= p + q - 1 resolvents, and the plain clauses'
    descendants never shrink in number); every clause has two literals or more."""
    if not shape or c.esc or c.f0 != 0 or c.bound < 0:
        return 0, 0
    cl = c.s0 + sum(len(S[i]) - 2 for i in c.disj)
    return cl, 2 * cl


# ------------------------------------------------------------------------------------- C47 step 2: the new budget
TRIAL_GUARD = 4  # a candidate without a formula whose estimate passes 4 times the clause budget is not written alone


def formula_b0(c, S, wctx):
    """A counting constraint with bound 0 after the gcd and no escape, written alone after the inlining, by
    formula (shortcut, now also with weights): (clauses, literals, its clauses, all without auxiliary
    variables), or None. Each term t of its plain form has the one clause (l, -t), so t is inlined in round 1:
    (l, D) for [D = 0], which is the soft clause itself, the clauses (l, -e) for [E = 1], and (l, -u) for a
    one-literal term u."""
    if c.esc or c.bound < 0:
        return None
    if wctx is not None:
        P = plan_w(c, *wctx)
        n = len(c.lits) + len(c.conj) + len(c.disj)
        if P.form != 0 or P.b != 0 or P.keep != n or P.cut:
            return None
    else:
        gd = 0
        for _, x in c.lits:
            gd = gcd(gd, x)
        if c.conj or c.disj:
            gd = gcd(gd, 1)
        if c.bound // gd != 0:
            return None
    free = [tuple(sorted({c.pref, -u}, key=key)) for u, _ in c.lits]
    free += [tuple(S[i]) for i in c.conj]
    for i in c.disj:
        free += [tuple(sorted({c.pref, -e}, key=key)) for e in S[i] if e != -c.pref]
    return len(free), sum(len(x) for x in free), free


def local_limited(d, weighted, live, A):
    """encInline's test of the clause ratio for a constraint written alone (live clauses, A variables)."""
    oc, ov = other(d, weighted)
    if weighted:
        return oc + live > 20 * (ov + A)
    return (ov + A) > 0 and (oc + live) // (ov + A) > 20


def trial_free(c, d, weighted, wctx):
    """The constraint written alone and inlined, with its own test of the clause ratio: (clauses, literals, its
    clauses without auxiliary variables)."""
    W = write([c], d["hard"], d["soft"], d["vars"], Counter(), wctx)
    gone = inline(W, *other(d, weighted), Counter(), weighted)
    out, _, _ = flush(W, gone)
    n = d["vars"]
    return len(out), sum(len(x) for x in out), [x for x in out if all(abs(y) <= n for y in x)]


def select_added(lst, d, sw, budget, wctx, weighted, written, cnt):
    """C47 step 2 (-acdc-budget-measure=1): encSelect with the delay gate and the order as before, each candidate
    sized after the inlining (by formula_b0 or shortcut_ns where they apply, else written alone), ordered by its
    literals, and kept while the clauses and literals it adds, those not written yet by a kept constraint,
    fit in budget times the formula's clauses and literals (first fit). written: the clauses without auxiliary
    variables of the kept constraints, shared by both lists."""
    H, S = d["hard"], d["soft"]
    gate_on = not (sw["gate_hard_only"] and not H)
    dbound = sw["max_delay"] if gate_on else -1
    deg = degree_keys(lst, H, S, sw)
    shape = (not weighted and not H and all(all(x > 0 for x in t) for t in S if len(t) >= 2)
             and all(t[0] < 0 for t in S if len(t) == 1))
    cand, gate_dropped = [], 0
    for i, c in enumerate(lst):
        c.delay = delay(c, wctx)
        if dbound >= 0 and c.delay > dbound:
            gate_dropped += 1
            c.est = None
            continue
        c.est = estimate(c, H, S, wctx)
        c.deg = deg[i]
        cand.append(i)
    if budget <= 0:
        return [lst[i] for i in cand], dict(kept=len(cand), dropped=0, used=0, used_lits=0, gate_dropped=gate_dropped)
    Fc = len(H) + len(S)
    caps = (budget * Fc, budget * (sum(map(len, H)) + sum(map(len, S))))
    sized = []
    for i in cand:
        c = lst[i]
        f = formula_b0(c, S, wctx)
        if f is None and shape and len(c.disj) >= 2:
            live = 1 + sum(len(S[j]) - 1 for j in c.disj)
            g = shortcut_ns(c, S, shape, local_limited(d, weighted, live, len(c.disj)))
            if g is not None:
                f = (g[0], g[1], [])
        if f is not None:
            cnt["sized_formula"] += 1
        elif c.est > TRIAL_GUARD * budget * Fc:
            cnt["too_big"] += 1
            continue
        else:
            f = trial_free(c, d, weighted, wctx)
            cnt["sized_alone"] += 1
        c.t_cl, c.t_lits, c.t_free = f
        sized.append(i)
    sized.sort(key=lambda i: ((lst[i].delay if sw["order_delay"] and gate_on else 0), lst[i].deg, lst[i].t_lits, i))
    used_cl = used_lits = 0
    keep = set()
    for i in sized:
        c = lst[i]
        new, mine = [], set()
        for x in c.t_free:
            if x not in written and x not in mine:
                mine.add(x)
                new.append(x)
        add_cl = c.t_cl - len(c.t_free) + len(new)
        add_lits = c.t_lits - sum(len(x) for x in c.t_free) + sum(len(x) for x in new)
        if used_cl + add_cl > caps[0] or used_lits + add_lits > caps[1]:
            continue
        keep.add(i)
        used_cl += add_cl
        used_lits += add_lits
        written.update(new)
    kept = [c for i, c in enumerate(lst) if i in keep]
    return kept, dict(kept=len(kept), dropped=len(cand) - len(kept), used=used_cl, used_lits=used_lits,
                      gate_dropped=gate_dropped)


def trial(c, d, weighted, wctx, limited):
    """The clauses and literals that the constraint c writes alone, after the inlining (with the global run's
    test of the clause ratio)."""
    W = write([c], d["hard"], d["soft"], d["vars"], Counter(), wctx)
    gone = inline(W, *other(d, weighted), Counter(), weighted, limited)
    out, _, _ = flush(W, gone)
    return len(out), sum(len(x) for x in out)


def lazy_select(cs, H, sw, name, budget, size, exact, lb):
    """select_by with sizes computed on demand: within each group of equal delay and degree keys the candidates
    come in the order of their lower bounds; one is sized (exact) when it comes first, and goes back in with its
    size; a sized one that comes first is the next in the order by size. First fit within the group stops at
    the first one that does not fit in the measure that orders (the later ones are no smaller)."""
    import heapq
    vals, dims = MEASURES[name]
    gate_on = not (sw["gate_hard_only"] and not H)
    groups = {}
    for i, c in enumerate(cs):
        if c.est is not None:
            groups.setdefault(((c.delay if sw["order_delay"] and gate_on else 0), c.deg), []).append(i)
    caps = [budget * size[x] for x in dims]
    used = [0] * len(dims)
    keep = set()
    for g in sorted(groups):
        heap = [(lb(cs[i], name), i, 0) for i in groups[g]]
        heapq.heapify(heap)
        while heap:
            v, i, sized = heapq.heappop(heap)
            c = cs[i]
            if not sized:
                exact(c)
                heapq.heappush(heap, (vals(c)[0], i, 1))
                continue
            x = vals(c)
            over = [used[j] + x[j] > caps[j] for j in range(len(dims))]
            if budget > 0 and any(over):
                if over[0]:
                    break
                continue
            keep.add(i)
            for j in range(len(dims)):
                used[j] += x[j]
    return [c for i, c in enumerate(cs) if i in keep]


def select_by(cs, H, sw, name, budget, size):
    """encSelect's order and first fit, by the measure name, every candidate sized: (kept, 0)."""
    vals, dims = MEASURES[name]
    gate_on = not (sw["gate_hard_only"] and not H)
    order = []
    for i, c in enumerate(cs):
        if c.est is None:  # left out by the delay gate
            continue
        v = vals(c)
        order.append(((c.delay if sw["order_delay"] and gate_on else 0), c.deg, v[0], i, v))
    order.sort(key=lambda o: o[:4])
    caps = [budget * size[x] for x in dims]
    used = [0] * len(dims)
    keep = set()
    for o in order:
        v = o[4]
        if budget > 0 and any(used[j] + v[j] > caps[j] for j in range(len(dims))):
            continue
        keep.add(o[3])
        for j in range(len(dims)):
            used[j] += v[j]
    return [c for i, c in enumerate(cs) if i in keep], 0


def measure_file(path, budgets, verify=False):
    weighted = path.parent.name.endswith("_wt")
    d = parse(path, weighted)
    js = d["js"]
    sw = switches(js)
    cs, ns, _ = build(d, sw, weighted)
    wctx = (d["sw"], sw) if weighted else None
    H, S = d["hard"], d["soft"]
    size = dict(clauses=len(H) + len(S), literals=sum(map(len, H)) + sum(map(len, S)))
    cnt0, _, kept0 = encode(d, sw, cs, ns, weighted)
    limited = bool(cnt0["limited"])
    shape = not H and all(all(x > 0 for x in t) for t in S if len(t) >= 2) and all(t[0] < 0 for t in S if len(t) == 1)
    stats = Counter()
    for c in cs + ns:
        c.t_cl = c.t_lits = None

    def formula(c):
        f = shortcut(c, S, weighted)
        return f if f is not None else shortcut_ns(c, S, shape, limited)

    def exact(c):
        if c.t_cl is not None:
            return
        f = formula(c)
        if f is not None and not verify:
            c.t_cl, c.t_lits = f
            stats["formula"] += 1
            return
        c.t_cl, c.t_lits = trial(c, d, weighted, wctx, limited)
        stats["alone"] += 1
        if verify:
            if f is not None and f != (c.t_cl, c.t_lits):
                raise RuntimeError(f"{path.name}: formula {f} != written alone {(c.t_cl, c.t_lits)}")
            lo = lower_bound(c, S, shape)
            if lo[0] > c.t_cl or lo[1] > c.t_lits:
                raise RuntimeError(f"{path.name}: lower bound {lo} > written alone {(c.t_cl, c.t_lits)}")
            stats["verified"] += 1

    def lb(c, name):
        lo = formula(c) or lower_bound(c, S, shape)
        return lo[1] if name in ("literals", "both") else lo[0]

    if verify:  # every candidate written alone, or a sample of those with a formula
        pool = [c for c in cs + ns if c.est is not None]
        if verify > 1:
            import random
            withf = [c for c in pool if formula(c) is not None]
            pool = random.Random(path.name).sample(withf, min(verify, len(withf)))
        for c in pool:
            exact(c)
        return [], [], stats
    for c in kept0:
        exact(c)
    # the constraints of the default run: estimate, written alone, written in the run (owners)
    cons = []
    for c in kept0:
        cons.append(dict(list="ns" if c.ns else "strict", form=c.form, est=c.est, t_cl=c.t_cl, t_lits=c.t_lits,
                         w_cl=c.w_cl, w_lits=c.w_lits, conj=len(c.conj), disj=len(c.disj), lits=len(c.lits),
                         esc=len(c.esc)))
    rows = []
    for name in MEASURES:
        for budget in (budgets if name != "now" else [sw["budget"]]):
            def fn(lst, is_ns, name=name, budget=budget):
                if name == "now":
                    kept, _ = select_by(lst, H, sw, name, budget, size)
                else:
                    kept = lazy_select(lst, H, sw, name, budget, size, exact, lb)
                return kept, dict(kept=len(kept), dropped=sum(1 for c in lst if c.est is not None) - len(kept),
                                  used=0, gate_dropped=sum(1 for c in lst if c.est is None))

            cnt, _, _ = encode(d, sw, cs, ns, weighted, select_fn=fn)
            if name == "now":  # the default run again: the same clauses
                assert cnt["clauses"] == js["clauses"] and cnt["literals"] == js["literals"], path
            rows.append(dict(family=path.parent.name, file=path.name, measure=name, budget=budget,
                             formula_clauses=size["clauses"], formula_literals=size["literals"],
                             candidates=sum(1 for c in cs if c.est is not None),
                             ns_candidates=sum(1 for c in ns if c.est is not None),
                             kept=cnt["budget_kept"], ns_kept=cnt.get("ns_kept", 0),
                             clauses=cnt["clauses"], literals=cnt["literals"], aux=cnt["aux"]))
    for r in rows:
        r["sized_alone"], r["sized_formula"] = stats["alone"], stats["formula"]
    return rows, cons, stats


def do_measures(a):
    import time
    files = sorted((p for p in DUMPS.glob("*/*.c46.txt") if a.family is None or p.parent.name == a.family),
                   key=lambda p: (p.stat().st_size, p.name))
    if a.max_bytes:
        files = [p for p in files if p.stat().st_size <= a.max_bytes]
    if a.min_bytes:
        files = [p for p in files if p.stat().st_size >= a.min_bytes]
    rows, agg, skipped = [], {}, Counter()
    for k, p in enumerate(files, 1):
        t0 = time.time()
        r, cons, stats = measure_file(p, a.budgets, (a.sample or 1) if a.verify else 0)
        rows += r
        skipped.update({f"{p.parent.name} {x}": v for x, v in stats.items()})
        if a.progress:
            print(f"  {k}/{len(files)} {p.name}: {time.time() - t0:.1f} s, {dict(stats)}", flush=True)
        for c in cons:
            g = agg.setdefault((p.parent.name, c["list"], c["form"]), Counter())
            g["n"] += 1
            for x in ("est", "t_cl", "t_lits", "w_cl", "w_lits", "conj", "disj", "lits", "esc"):
                g[x] += c[x] or 0
        if k % 50 == 0:
            print(f"  {k}/{len(files)}", flush=True)
    out = RES / ("c47_measures.csv" if a.family is None else f"c47_measures_{a.family}.csv")
    if a.verify:
        print(f"verified: {dict(skipped)}")
        return 0
    with open(out, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=list(rows[0]))
        w.writeheader()
        w.writerows(rows)
    with open(out.with_suffix(".json"), "w") as fh:
        json.dump(dict(sized=dict(skipped), budgets=a.budgets,
                       constraints=[dict(family=f, list=l, form=fo, **g) for (f, l, fo), g in sorted(agg.items())]),
                  fh, indent=1)
    print(f"{len(rows)} rows -> {out}; candidates sized: {dict(skipped)}")
    return 0


FAMILIES = ["set-covering", "kbtree", "qcp_wt", "drmx-atmostk_wt", "drmx-cryptogen_wt", "mpe_wt"]


def do_hardened(a):
    """Set covering: which coverage clauses Lemma 2.4''s constraints make hard. Each such constraint has bound 0
    and no escape, and writes after the inlining the coverage clause of each of its terms (shortcut); so the
    constraints kept by the default run harden some coverage clauses, all candidates harden all of them, and each
    hardened clause costs its literals once if identical clauses are written once."""
    import re
    groups = {}
    for p in sorted((DUMPS / "set-covering").glob("*.c46.txt")):
        d = parse(p, False)
        sw = switches(d["js"])
        cs, ns, _ = build(d, sw)
        _, _, kept = encode(d, sw, cs, ns)
        S = d["soft"]
        binary = {frozenset(t): i for i, t in reversed(list(enumerate(S))) if len(t) == 2}

        def clauses_of(c):
            assert c.bound == 0 and not c.esc and not c.disj, p.name
            return set(c.conj) | {binary[frozenset((c.pref, -u))] for u, _ in c.lits}

        every, now = set(), set()
        for c in cs:
            every |= clauses_of(c)
        for c in kept:
            if not c.ns:
                now |= clauses_of(c)
        g = ("scpnre to scpnrh" if p.name.startswith("scpnr") else "scpcyc" if p.name.startswith("scpcyc")
             else "scpclr" if p.name.startswith("scpclr") else "scp4, scp5, scp6")
        G = groups.setdefault(g, Counter())
        G["files"] += 1
        G["coverage"] += sum(1 for t in S if len(t) >= 2)
        G["formula_literals"] += sum(map(len, S))
        G["formula_clauses"] += len(S)
        G["candidates"] += len(cs)
        G["kept"] += sum(1 for c in kept if not c.ns)
        G["hard_now"] += len(now)
        G["hard_all"] += len(every)
        G["lits_now"] += sum(c.w_lits for c in kept if not c.ns)
        G["lits_all_once"] += sum(len(S[i]) for i in every)
    print("| set covering | files | Lemma 2.4' constraints kept now | coverage clauses hard now | "
          "their literals now / formula | all constraints, each clause once: literals / formula |")
    print("|---|---:|---|---|---:|---:|")
    for g in ("scpnre to scpnrh", "scp4, scp5, scp6", "scpcyc", "scpclr"):
        G = groups[g]
        print(f"| {g} | {G['files']} | {G['kept']:,} of {G['candidates']:,} | {G['hard_now']:,} of {G['coverage']:,} | "
              f"{G['lits_now'] / G['formula_literals']:.2f} | {G['lits_all_once'] / G['formula_literals']:.2f} |")
    return 0


def do_report(a):
    import statistics as st
    rows, cons = [], []
    for f in FAMILIES:
        pc, pj = RES / f"c47_measures_{f}.csv", RES / f"c47_measures_{f}.json"
        if not pc.exists():
            print(f"(no results for {f})")
            continue
        rows += list(csv.DictReader(open(pc)))
        cons += json.load(open(pj))["constraints"]
    print("The default run's constraints: the estimate against what they write after the inlining")
    print("| family | list | form | constraints | estimate | clauses written | literals written | "
          "estimate / clauses | literals per clause |")
    print("|---|---|---|---:|---:|---:|---:|---:|---:|")
    for c in cons:
        print(f"| {c['family']} | {c['list']} | {c['form']} | {c['n']:,} | {c['est']:,} | {c['w_cl']:,} | "
              f"{c['w_lits']:,} | {c['est'] / max(1, c['w_cl']):.2f} | {c['w_lits'] / max(1, c['w_cl']):.1f} |")
    print("\nEach measure: the clauses and literals written against the formula's (median over the files), "
          "the constraints kept (both lists, all files)")
    print("| family | measure | budget | clauses / formula | literals / formula | max literals / formula | kept | "
          "files changed |")
    print("|---|---|---:|---:|---:|---:|---:|---:|")
    by = {}
    for r in rows:
        by.setdefault((r["family"], r["measure"], float(r["budget"])), []).append(r)
    for f in FAMILIES:
        now = {r["file"]: r for r in by.get((f, "now", 2.0), [])}
        for (ff, m, b), rs in sorted(by.items(), key=lambda kv: (list(MEASURES).index(kv[0][1]), kv[0][2])):
            if ff != f:
                continue
            cr = [int(r["clauses"]) / int(r["formula_clauses"]) for r in rs]
            lr = [int(r["literals"]) / int(r["formula_literals"]) for r in rs]
            kept = sum(int(r["kept"]) + int(r["ns_kept"]) for r in rs)
            changed = sum(1 for r in rs if (r["clauses"], r["literals"]) != (now[r["file"]]["clauses"],
                                                                             now[r["file"]]["literals"]))
            print(f"| {f} | {m} | {b:g} | {st.median(cr):.2f} | {st.median(lr):.2f} | {max(lr):.2f} | {kept:,} | "
                  f"{changed} |")
    return 0


def do_check(a):
    files = sorted(p for p in DUMPS.glob("*/*.c46.txt") if a.family is None or p.parent.name == a.family)
    if a.limit:
        files = files[: a.limit]
    tally = Counter()
    for p in files:
        r = check_file(p)
        tally[(r["family"], r["status"])] += 1
        if r["status"] != "same":
            print(r["family"], r["file"], r["status"], r.get("detail"), flush=True)
    for k, v in sorted(tally.items()):
        print(*k, v)
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    c = sub.add_parser("check")
    c.add_argument("--family")
    c.add_argument("--limit", type=int)
    m = sub.add_parser("measures")
    m.add_argument("--family")
    m.add_argument("--budgets", type=float, nargs="+", default=[1.0, 2.0])
    m.add_argument("--verify", action="store_true", help="size every candidate alone; check the formula and bound")
    m.add_argument("--max-bytes", type=int, help="only dumps up to this size")
    m.add_argument("--min-bytes", type=int, help="only dumps from this size")
    m.add_argument("--sample", type=int, help="with --verify: this many candidates with a formula per file")
    m.add_argument("--progress", action="store_true")
    sub.add_parser("report")
    sub.add_parser("hardened")
    a = ap.parse_args(argv[1:])
    return {"check": do_check, "measures": do_measures, "report": do_report, "hardened": do_hardened}.get(
        a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
