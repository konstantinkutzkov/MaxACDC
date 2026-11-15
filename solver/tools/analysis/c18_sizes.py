#!/usr/bin/env python3
"""C18, step 2: the sizes of the encodings of the constraints, and the strength of weaker forms (solver/PLAN.md,
C18, step 2).

    python3 -I tools/analysis/c18_sizes.py run [--jobs 6] [--dives 10] [--group c17 maxcut-lib panel] [--limit N]
    python3 -I tools/analysis/c18_sizes.py report
    python3 -I tools/analysis/c18_sizes.py selftest [--count 200] [--seed 1]   # brute force on small cases

Instances, by group: c17, the C17 sample (data/README.md, section 7); maxcut-lib, the MaxSAT Lib family maxcut
(data/sets.csv, sets mse-maxcut-*); lib, the MaxSAT Lib family ramsey (data/README.md, section 8); panel, our
Max 2-SAT and Max-Cut sets (data/sets.csv: generated, Borchers 2-SAT, Biq Mac). Only unweighted instances; a weighted one gets a row with weighted = 1 and nothing else. One row per
instance in results/c18_sizes.csv.

The constraints are those of C17 step 1 (tools/analysis/c17_inventory.py): Lemma 2.4' after unit propagation over
the hard clauses, in the fork's orientation, with merged and cancelled one-literal terms, escapes, and the void ones
(which can never cut) left out. Each constraint C(l) reads: l, or an escape, or the true terms weigh at most b. Its
kinds: fixed (b < 0, no escape: a unit clause), preference (b < 0 with escapes: one clause), counting (b >= 0).
The weights and the bound of a counting constraint are first divided by the gcd of the weights (floor for the
bound), which gives the same constraint: in Max-Cut every term has weight 2, from the two clauses of an edge.

Sizes of the exact encodings, per constraint, in clauses and auxiliary variables:
  plain    the family: one clause per minimal set of terms that weighs more than b (no auxiliary variables);
  seq      Sinz's sequential counter (unit weights; its n - 1 overflow clauses carry the condition), or for weighted
           terms the bound n(2b + 1) clauses and (n - 1)b variables of the weighted sequential counter;
  gte      the generalized totalizer (the totalizer for unit weights): a balanced tree, outputs cut at b + 1, only
           the upward clauses, the root reduced to its overflow output, plus the clause (l v escapes v -o);
  best     per constraint the smallest of plain (if written at all, at most 10^7 clauses), seq and gte, by clauses
           plus auxiliary variables.
Shared by all forms and counted apart (inputs): an auxiliary literal for each escape from a hard clause of three or
more literals ("R all false", its |R| binary clauses), and for each term that is not a literal ([D = 0] of a long
soft clause (l v D): one clause; [E = 1] of a long soft clause (-l v E): |E| binary clauses). This grows with the
square of the clause length. The shared variant (inputs_shared) gives every hard or soft clause that some escape or
term uses one prefix chain P_j = (z_1 v ... v z_j) and one suffix chain S_j = (z_j v ... v z_m) (two upward clauses
per link), so that "every literal but z_i false" is an auxiliary literal with the two clauses (-u v -P_{i-1}),
(-u v -S_{i+1}), and "some literal but z_i true" one with (-P_{i-1} v t), (-S_{i+1} v t): linear in the length.
[D = 0] there is MaxCDCL's own literal -p_c of the soft clause, so it costs nothing.

Strength of weaker forms of the counting constraints (b >= 0): random dives as in C17 step 1 (a random variable, a
random value, unit propagation over the hard clauses, the other value on a conflict). When 25% and 50% of the
variables free at the root are assigned, every counting constraint that the full constraint prunes (l false, every escape closed,
true terms weigh more than b) is checked against three weaker forms:
  one      a single clause: the terms by decreasing score until their weight exceeds b;
  sample   a random sample of minimal sets, as many clauses as gte has (the same budget), at most 2,000;
           the whole family if it is no larger;
  half     a counter over the half of the terms with the highest score.
The score of a literal is J(x) - J(-x), J(x) the sum of 2^-|c| over the clauses (hard and soft) that contain x
(Jeroslow-Wang, against the complement); a term that is not a literal scores 0. An exact form keeps every pruning.
"""
from __future__ import annotations

import argparse
import csv
import math
import random
import statistics as st
import sys
from collections import Counter
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c17_inventory as inv  # noqa: E402
from wcnf import read  # noqa: E402  (c17_inventory puts solver/tools on the path)

SOLVER = inv.SOLVER
DATA = inv.REPO / "data"
CSV = SOLVER / "results" / "c18_sizes.csv"
GROUPS = ("c17", "maxcut-lib", "lib", "panel")
LIB = ("ramsey",)  # further MaxSAT Lib families under data/mse (data/README.md, section 8)
MAXCUT_LIB =("mse-maxcut-bipartite", "mse-maxcut-dimacs", "mse-maxcut-random", "mse-maxcut-spinglass")
PANEL = ("gen-gnp-d4", "gen-gnp-d6", "gen-gnp-d10", "gen-gnp-d16", "gen-maxcut-reg3", "gen-maxcut-reg4",
         "gen-maxcut-sbm", "gen-paper-biased", "gen-paper-random_support", "gen-paper-unbiased", "borchers-2sat",
         "biqmac-rudy", "biqmac-ising")
FRACTIONS = (0.25, 0.50)
PLAIN_CAP = 10 ** 7
SAMPLE_CAP = 2000
FORMS = ("plain", "seq", "gte", "best")
WEAK = ("one", "sample", "half")


def instances(groups, limit):
    out = []
    if "c17" in groups:
        out += [("c17", f, p, "auto") for f, p in inv.instances(inv.FAMILIES, limit)]
    if "lib" in groups:
        out += [("lib", f, p, "auto") for f, p in inv.instances(LIB, limit)]
    rows = list(csv.DictReader(open(DATA / "sets.csv")))
    for g, sets in (("maxcut-lib", MAXCUT_LIB), ("panel", PANEL)):
        if g not in groups:
            continue
        for s in sets:
            rr = [r for r in rows if r["set"] == s]
            out += [(g, s, DATA / r["instance"], r["format"]) for r in (rr[:limit] if limit else rr)]
    return out


# ---------------------------------------------------------------------------------------------- sizes of the forms
def plain_count(weights, b):
    """The number of minimal sets of terms that weigh more than b (b >= 0). A set is minimal if dropping its
    lightest term leaves at most b; each set is counted at its last term in decreasing order of weight."""
    ws = sorted(weights, reverse=True)
    cnt = [0] * (b + 1)
    cnt[0] = 1
    total = 0
    for w in ws:
        for s in range(max(0, b - w + 1), b + 1):
            total += cnt[s]
        for s in range(b, w - 1, -1):
            cnt[s] += cnt[s - w]
    return total


def seq_size(weights, b):
    """(clauses, auxiliary variables) of the sequential counter for 'at most b' (b >= 0, more terms than b)."""
    n = len(weights)
    if b == 0:
        return n, 0
    if all(w == 1 for w in weights):
        return 2 * n * b + n - 3 * b - 1, b * (n - 1)
    return n * (2 * b + 1), b * (n - 1)


def gte_build(weights, b, emit=None, first_aux=None):
    """The generalized totalizer for 'sum w_i x_i <= b' over the inputs 1..n (n >= 2): a balanced tree, values cut
    at K = b + 1, upward clauses only, the root reduced to the output K. With emit, the clauses are written as lists
    of literals, the auxiliary variables numbered from first_aux. Returns (clauses, auxiliary variables, the root's
    output literal or None)."""
    n, K = len(weights), b + 1
    state = {"aux": 0, "clauses": 0, "next": first_aux}

    def new():
        state["aux"] += 1
        if emit is None:
            return None
        v = state["next"]
        state["next"] += 1
        return v

    def node(lo, hi, root):
        if hi - lo == 1:
            return {min(weights[lo], K): lo + 1}
        mid = (lo + hi) // 2
        A, C = node(lo, mid, False), node(mid, hi, False)
        out = {}
        for a, la in [(0, None)] + sorted(A.items()):
            for c, lc in [(0, None)] + sorted(C.items()):
                if a == 0 and c == 0:
                    continue
                v = min(a + c, K)
                if root and v < K:
                    continue
                if v not in out:
                    out[v] = new()
                state["clauses"] += 1
                if emit is not None:
                    emit(([-la] if la else []) + ([-lc] if lc else []) + [out[v]])
        return out

    out = node(0, n, True)
    return state["clauses"], state["aux"], out.get(K)


def gte_size(weights, b):
    """(clauses, auxiliary variables) of the generalized totalizer, with the clause (l v escapes v -o)."""
    c, a, _ = gte_build(weights, b)
    return c + 1, a


def gen_seq(n, k, guard=()):
    """Sinz's sequential counter for 'at most k of x_1..x_n' (inputs 1..n, auxiliary variables from n + 1); the
    guard literals are added to the overflow clauses. Returns (clauses, auxiliary variables)."""
    g = list(guard)
    if k == 0:
        return [[-i] + g for i in range(1, n + 1)], 0
    s = lambda i, j: n + (i - 1) * k + j  # noqa: E731  (i in 1..n-1, j in 1..k)
    cl = [[-1, s(1, 1)]] + [[-s(1, j)] for j in range(2, k + 1)]
    for i in range(2, n):
        cl += [[-i, s(i, 1)], [-s(i - 1, 1), s(i, 1)]]
        for j in range(2, k + 1):
            cl += [[-i, -s(i - 1, j - 1), s(i, j)], [-s(i - 1, j), s(i, j)]]
        cl.append([-i, -s(i - 1, k)] + g)
    cl.append([-n, -s(n - 1, k)] + g)
    return cl, k * (n - 1)


def chain_cost(m, positions):
    """(auxiliary variables, clauses) of the shared form for one clause of m literals whose positions (0-based)
    in the set are used: the prefix chain up to the last one, the suffix chain from the first one, and per position
    one auxiliary literal with at most two clauses."""
    lo, hi = min(positions), max(positions)
    pre, suf = max(0, hi - 1), max(0, m - 2 - lo)
    aux = pre + suf + len(positions)
    clauses = 2 * (pre + suf) + sum((i >= 1) + (i <= m - 2) for i in positions)
    return aux, clauses


# ------------------------------------------------------------------------------------------------- one instance
def jw_scores(clauses):
    J = Counter()
    for c in clauses:
        for x in c:
            J[x] += 2.0 ** -len(c)
    return J


def term_list(c):
    """The terms of C(l): (weight, kind, payload)."""
    return ([(w, "lit", x) for x, w in sorted(c.lits.items())] + [(1, "conj", d) for d in c.conj]
            + [(1, "disj", e) for e in c.disj])


def term_true(t, value):
    _, kind, p = t
    if kind == "lit":
        return value(p) == 1
    if kind == "conj":
        return all(value(x) == 1 for x in p)
    return any(value(x) == 1 for x in p)


def minimal_sample(weights, b, budget, rng):
    """Up to budget distinct random minimal sets (as bit masks over the term indices)."""
    n, out, tries = len(weights), set(), 0
    unit = all(w == 1 for w in weights)
    while len(out) < budget and tries < 4 * budget:
        tries += 1
        if unit:
            idx = rng.sample(range(n), b + 1)
        else:
            order = list(range(n))
            rng.shuffle(order)
            idx, tot = [], 0
            for i in order:
                idx.append(i)
                tot += weights[i]
                if tot > b:
                    break
            for i in sorted(idx, key=lambda i: weights[i]):  # make it minimal
                if tot - weights[i] > b:
                    idx.remove(i)
                    tot -= weights[i]
        m = 0
        for i in idx:
            m |= 1 << i
        out.add(m)
    return list(out)


def analyze(job):
    group, family, path, fmt, dives = job
    inst = read(str(path), fmt)
    row = {"group": group, "family": family, "instance": str(path.relative_to(DATA)),
           "weighted": int(any(w != 1 for w, _ in inst.soft))}
    if row["weighted"]:
        return row
    hard_in = [h for h in (inv.normalize(c) for c in inst.hard) if h is not None]
    soft_in = [s for s in (inv.normalize(c) for _, c in inst.soft) if s is not None]
    n = max([abs(x) for c in inst.hard for x in c] + [abs(x) for _, c in inst.soft for x in c] + [0])
    row.update({"vars": n, "f_clauses": len(inst.hard) + len(inst.soft),
                "f_lits": sum(len(c) for c in inst.hard) + sum(len(c) for _, c in inst.soft)})
    s = inv.setup(n, hard_in, soft_in)
    row["root_conflict"] = int(s is None)
    if s is None:
        return row
    prop, root, free, cons = s["prop"], s["root"], s["free"], s["cons"]["fork"]
    row["free"] = len(free)
    kinds = Counter()
    size = {f: [0, 0] for f in FORMS}  # clauses, auxiliary variables
    plain_log, plain_over = [], 0
    inputs = [0, 0]  # auxiliary variables, clauses
    nterms, bounds, weighted_terms = [], [], 0
    counting = []
    for c in cons:
        if c.void:
            kinds["void"] += 1
            continue
        kinds[{"fixed": "fixed", "preference": "preference", "bound": "counting"}[c.kind]] += 1
        long_esc = [r for r in c.esc if len(r) >= 2]
        inputs[0] += len(long_esc) + len(c.conj) + len(c.disj)
        inputs[1] += sum(len(r) for r in long_esc) + len(c.conj) + sum(len(e) for e in c.disj)
        if c.kind != "bound":
            for f in FORMS:
                size[f][0] += 1
            continue
        terms = term_list(c)
        g = 0
        for w, _, _ in terms:
            g = math.gcd(g, w)
        ws = [w // g for w, _, _ in terms]
        b = c.bound // g
        nterms.append(len(ws))
        bounds.append(b)
        weighted_terms += any(w > 1 for w in ws)
        p = plain_count(ws, b)
        plain_log.append(math.log10(p))
        sq = seq_size(ws, b)
        gt = gte_size(ws, b) if len(ws) >= 2 else (p, 0)
        cand = [sq, gt] + ([(p, 0)] if p <= PLAIN_CAP else [])
        bst = min(cand, key=lambda x: x[0] + x[1])
        if p > PLAIN_CAP:
            plain_over += 1
        size["plain"][0] += p
        for f, x in (("seq", sq), ("gte", gt), ("best", bst)):
            size[f][0] += x[0]
            size[f][1] += x[1]
        counting.append((c, terms, ws, b, gt[0], p))
    for k in ("fixed", "preference", "counting", "void"):
        row[f"n_{k}"] = kinds.get(k, 0)
    for f in FORMS:
        row[f"{f}_clauses"], row[f"{f}_aux"] = size[f]
    total = size["plain"][0]  # may be astronomically large: kept as log10
    row["plain_clauses"] = ""
    row["plain_log10"] = round(math.log10(total), 4) if total else ""
    row["plain_over_cap"] = plain_over
    row["plain_log10_max"] = round(max(plain_log), 2) if plain_log else ""
    row["inputs_aux"], row["inputs_clauses"] = inputs
    # the shared form of the inputs: prefix and suffix chains per hard clause (escapes) and per soft clause (terms)
    hard, soft = s["hard"], s["soft"]
    hocc = {}
    for i, h in enumerate(hard):
        for x in h:
            hocc.setdefault(x, []).append(i)
    used_h, used_s = {}, {}
    for c in cons:
        if c.void or c.kind == "fixed":
            continue
        for i in hocc.get(-c.lit, ()):
            if len(hard[i]) >= 3:
                used_h.setdefault(i, set()).add(hard[i].index(-c.lit))
        if c.disj:
            for i in s["soft_occ"].get(-c.lit, ()):
                if len(soft[i]) >= 3:
                    used_s.setdefault(i, set()).add(soft[i].index(-c.lit))
    shared = [0, 0]
    for cl, used in ((hard, used_h), (soft, used_s)):
        for i, pos in used.items():
            a, k = chain_cost(len(cl[i]), pos)
            shared[0] += a
            shared[1] += k
    row["shared_aux"], row["shared_clauses"] = shared
    row["terms_median"] = st.median(nterms) if nterms else ""
    row["terms_max"] = max(nterms) if nterms else ""
    row["bound_median"] = st.median(bounds) if bounds else ""
    row["weighted_terms"] = weighted_terms
    # the weaker forms of the counting constraints, on the dives
    J = jw_scores(list(hard_in) + list(soft_in))
    score = lambda x: J[x] - J[-x]  # noqa: E731
    rng = random.Random(f"{row['instance']}:forms")
    weak = []
    for c, terms, ws, b, budget, p in counting:
        sc = [score(t[2]) if t[1] == "lit" else 0.0 for t in terms]
        order = sorted(range(len(terms)), key=lambda i: (-sc[i], i))
        one, tot = 0, 0
        for i in order:
            one |= 1 << i
            tot += ws[i]
            if tot > b:
                break
        full = p <= budget
        half = set(order[:(len(terms) + 1) // 2])
        weak.append([c, terms, ws, b, one, full, None, half, min(budget, SAMPLE_CAP)])  # the sample: at first use
    got = Counter()
    for k in range(dives if free else 0):
        drng = random.Random(f"{row['instance']}:{k}")
        order = free[:]
        drng.shuffle(order)
        nxt = 0
        for v in order:
            if nxt == len(FRACTIONS):
                break
            if prop.val[v] != 0:
                continue
            pos = len(prop.trail)
            lit = v if drng.random() < 0.5 else -v
            if not (prop.assign(lit) and prop.propagate()):
                prop.backtrack(pos)
                if not (prop.assign(-lit) and prop.propagate()):
                    prop.backtrack(pos)
                    break
            done = (len(prop.trail) - root) / len(free)
            while nxt < len(FRACTIONS) and done >= FRACTIONS[nxt]:
                tag = int(FRACTIONS[nxt] * 100)
                got[f"{tag}_reached"] += 1
                for item in weak:
                    c, terms, ws, b, one, full, sample, half, budget = item
                    if not inv.prunes(c, prop.value)[0]:
                        continue
                    if sample is None and not full:
                        sample = item[6] = minimal_sample(ws, b, budget, rng)
                    got[f"{tag}_pruned"] += 1
                    true = 0
                    for i, t in enumerate(terms):
                        if term_true(t, prop.value):
                            true |= 1 << i
                    got[f"{tag}_one"] += (one & ~true) == 0
                    got[f"{tag}_sample"] += full or any((m & ~true) == 0 for m in sample)
                    got[f"{tag}_half"] += sum(ws[i] for i in half if (true >> i) & 1) > b
                nxt += 1
        prop.backtrack(root)
    for f in FRACTIONS:
        tag = int(f * 100)
        for k in ("reached", "pruned") + WEAK:
            row[f"dive{tag}_{k}"] = got.get(f"{tag}_{k}", 0)
    return row


# ---------------------------------------------------------------------------------------------------------- tests
def check_encoding(nv, clauses, weights, b):
    """Unit propagation on the encoding, for every partial assignment of the inputs 1..n: a conflict exactly when
    the true inputs weigh more than b; otherwise an open input is forced false exactly when its weight exceeds the
    slack, and no input is forced true."""
    n = len(weights)
    for pattern in range(3 ** n):
        vals, p = [], pattern
        for _ in range(n):
            vals.append(p % 3 - 1)
            p //= 3
        prop = inv.Prop(nv, clauses)
        ok = all(prop.assign(u) for u in prop.root_units) and prop.propagate()
        assert ok, "the encoding alone gives a conflict"
        for i, x in enumerate(vals):
            if x:
                ok = ok and prop.assign((i + 1) * x)
        ok = ok and prop.propagate()
        t = sum(w for w, x in zip(weights, vals) if x == 1)
        if t > b:
            assert not ok, f"no conflict: weights {weights}, bound {b}, pattern {vals}"
            continue
        assert ok, f"a conflict without violation: weights {weights}, bound {b}, pattern {vals}"
        for i, x in enumerate(vals):
            if x == 0:
                forced = prop.value(i + 1)
                assert forced != 1, "an input forced true"
                assert (forced == -1) == (weights[i] > b - t), \
                    f"propagation: weights {weights}, bound {b}, pattern {vals}, input {i + 1}"


def gen_chain(m, positions):
    """The shared form for the escapes of one clause (z_0 .. z_{m-1} = variables 1..m, auxiliary variables from
    m + 1): returns (clauses, auxiliary variables, u by position), u_i meaning "every literal but z_i false"."""
    nxt = [m + 1]

    def new():
        nxt[0] += 1
        return nxt[0] - 1

    cl, lo, hi = [], min(positions), max(positions)
    P, S = {0: 1}, {m - 1: m}
    for j in range(1, hi):
        P[j] = new()
        cl += [[-(j + 1), P[j]], [-P[j - 1], P[j]]]
    for j in range(m - 2, lo, -1):
        S[j] = new()
        cl += [[-(j + 1), S[j]], [-S[j + 1], S[j]]]
    u = {}
    for i in sorted(positions):
        u[i] = new()
        if i >= 1:
            cl.append([-u[i], -P[i - 1]])
        if i <= m - 2:
            cl.append([-u[i], -S[i + 1]])
    return cl, nxt[0] - m - 1, u


def selftest(count=200, seed=1):
    """The plain count against brute force; the clause and variable counts of seq and gte against the generated
    encodings; the generated encodings, active (condition false), by unit propagation (check_encoding); the shared
    form of the escapes against its count, and by unit propagation on every assignment of the clause."""
    rng = random.Random(seed)
    checked = Counter()
    for _ in range(count):
        m = rng.randint(3, 7)
        pos = set(rng.sample(range(m), rng.randint(1, m)))
        cl, a, u = gen_chain(m, pos)
        assert (a, len(cl)) == chain_cost(m, pos), f"chain size: {m}, {sorted(pos)}"
        for mask in range(2 ** m):
            prop = inv.Prop(m + a, cl)
            ok = all(prop.assign((j + 1) if (mask >> j) & 1 else -(j + 1)) for j in range(m)) and prop.propagate()
            assert ok, "the shared form alone gives a conflict"
            for i in pos:
                others = any((mask >> j) & 1 for j in range(m) if j != i)
                assert (prop.value(u[i]) == -1) == others, f"chain: {m}, {sorted(pos)}, {mask:b}, position {i}"
        checked["chain"] += 1
    for _ in range(count):
        n = rng.randint(1, 6)
        ws = [1] * n if rng.random() < 0.5 else [rng.choice((1, 1, 1, 2, 3)) for _ in range(n)]
        b = rng.randint(0, sum(ws))
        brute = 0
        for m in range(1, 2 ** n):
            S = [ws[i] for i in range(n) if (m >> i) & 1]
            brute += sum(S) > b and sum(S) - min(S) <= b
        assert plain_count(ws, b) == brute, f"plain count: {ws}, {b}"
        checked["plain"] += 1
        if b >= sum(ws) or n < 2:
            continue  # never cuts
        cl = []
        c_gte, a_gte, o = gte_build(ws, b, cl.append, n + 1)
        cl.append([-o])  # the condition false: the constraint is active
        assert (c_gte + 1, a_gte) == gte_size(ws, b) and len(cl) == c_gte + 1
        check_encoding(n + a_gte, cl, ws, b)
        checked["gte"] += 1
        if all(w == 1 for w in ws):
            cl, a = gen_seq(n, b)
            assert (len(cl), a) == seq_size(ws, b), f"seq size: n {n}, b {b}"
            check_encoding(n + a, cl, ws, b)
            checked["seq"] += 1
    print("selftest passed:", dict(checked))
    return 0


# ---------------------------------------------------------------------------------------------------------- driver
def do_run(a):
    jobs = [(g, f, p, fmt, a.dives) for g, f, p, fmt in instances(a.group or GROUPS, a.limit)]
    rows = []
    with ProcessPoolExecutor(max_workers=a.jobs) as ex:
        for k, row in enumerate(ex.map(analyze, jobs, chunksize=1), 1):
            rows.append(row)
            if k % 50 == 0 or k == len(jobs):
                print(f"  {k}/{len(jobs)} instances", flush=True)
    fields = []
    for r in rows:
        fields += [k for k in r if k not in fields]
    out = Path(a.out) if a.out else CSV
    with open(out, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=fields)
        w.writeheader()
        w.writerows(rows)
    print(f"{len(rows)} instances; {out}; weighted (skipped): {sum(int(r['weighted']) for r in rows)}; "
          f"root conflicts: {sum(int(r.get('root_conflict') or 0) for r in rows)}")
    return 0


def do_report(a):
    rows = [r for r in csv.DictReader(open(a.out or CSV)) if r["weighted"] == "0" and r.get("root_conflict") == "0"]
    fams = []
    for r in rows:
        if (r["group"], r["family"]) not in fams:
            fams.append((r["group"], r["family"]))

    def tot(rr, k):
        return sum(float(r[k] or 0) for r in rr)

    def med(xs):
        return st.median(xs) if xs else None

    def fmt(x, pct=False):
        if x is None:
            return "-"
        if pct:
            return f"{x:.0%}"
        return f"{x:.3g}" if x < 1000 else f"{x:.2e}"

    print("(a) The constraints by kind, as a share of the variables free at the root (fork's orientation)\n")
    print("| group | family | instances | fixed | preference | counting | void |")
    print("|---|---|---:|---:|---:|---:|---:|")
    for g, f in fams:
        rr = [r for r in rows if r["family"] == f]
        nf = tot(rr, "free")
        print(f"| {g} | {f} | {len(rr)} | " + " | ".join(fmt(tot(rr, f'n_{k}') / nf, True) if nf else "-"
                                                      for k in ("fixed", "preference", "counting", "void")) + " |")
    print("\n(b) Clauses of each exact form, as a multiple of the formula's clauses (median over the instances; "
          "inputs: the auxiliary literals for long escapes and non-literal terms, the same for every form, one per "
          "pair or shared per clause)\n")
    print("| group | family | plain family | sequential counter | totalizer | best per constraint | inputs, per pair "
          "| inputs, shared |")
    print("|---|---|---:|---:|---:|---:|---:|---:|")
    for g, f in fams:
        rr = [r for r in rows if r["family"] == f]
        lg = med([float(r["plain_log10"]) - math.log10(float(r["f_clauses"])) for r in rr if r["plain_log10"]])
        cells = ["-" if lg is None else fmt(10 ** lg) if lg < 300 else f"1e+{lg:.0f}"]
        cells += [fmt(med([float(r[f"{x}_clauses"]) / float(r["f_clauses"]) for r in rr]))
                  for x in ("seq", "gte", "best", "inputs", "shared")]
        print(f"| {g} | {f} | " + " | ".join(cells) + " |")
    print("\n(c) Auxiliary variables of each exact form, as a multiple of the formula's variables (median over "
          "the instances)\n")
    print("| group | family | sequential counter | totalizer | best per constraint | inputs, per pair | inputs, shared |")
    print("|---|---|---:|---:|---:|---:|---:|")
    for g, f in fams:
        rr = [r for r in rows if r["family"] == f]
        cells = [fmt(med([float(r[f"{x}_aux"]) / float(r["vars"]) for r in rr]))
                 for x in ("seq", "gte", "best", "inputs", "shared")]
        print(f"| {g} | {f} | " + " | ".join(cells) + " |")
    print("\n(d) Counting constraints: their terms and bounds, and those whose plain family has more than "
          f"{PLAIN_CAP:.0e} clauses\n")
    print("| group | family | counting constraints | terms, median | terms, max | bound, median | "
          "with weights above 1 | plain family too large | largest plain family (log10) |")
    print("|---|---|---:|---:|---:|---:|---:|---:|---:|")
    for g, f in fams:
        rr = [r for r in rows if r["family"] == f]
        nc = tot(rr, "n_counting")
        if not nc:
            print(f"| {g} | {f} | 0 | - | - | - | - | - | - |")
            continue
        tm = med([float(r["terms_median"]) for r in rr if r["terms_median"]])
        bm = med([float(r["bound_median"]) for r in rr if r["bound_median"]])
        tx = max(int(float(r["terms_max"])) for r in rr if r["terms_max"])
        lg = max(float(r["plain_log10_max"]) for r in rr if r["plain_log10_max"])
        print(f"| {g} | {f} | {int(nc)} | {fmt(tm)} | {tx} | {fmt(bm)} | {fmt(tot(rr, 'weighted_terms') / nc, True)} "
              f"| {fmt(tot(rr, 'plain_over_cap') / nc, True)} | {lg:.1f} |")
    for frac in FRACTIONS:
        tag = int(frac * 100)
        print(f"\n(e) Share of the full counting constraints' prunings kept by weaker forms, at {frac:.0%} of the "
              "free variables assigned (pooled over the dives)\n")
        print("| group | family | dives reaching it | prunings | one clause | sample, budget of the totalizer | "
              "counter over half the terms |")
        print("|---|---|---:|---:|---:|---:|---:|")
        for g, f in fams:
            rr = [r for r in rows if r["family"] == f]
            pr = tot(rr, f"dive{tag}_pruned")
            if not tot(rr, "n_counting"):
                continue
            cells = [fmt(tot(rr, f"dive{tag}_{k}") / pr, True) if pr else "-" for k in WEAK]
            print(f"| {g} | {f} | {int(tot(rr, f'dive{tag}_reached'))} | {int(pr)} | " + " | ".join(cells) + " |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("run")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--dives", type=int, default=10)
    p.add_argument("--limit", type=int, default=0, help="instances per family or set (0: all)")
    p.add_argument("--group", nargs="*", choices=GROUPS)
    p.add_argument("--out")
    p = sub.add_parser("report")
    p.add_argument("--out")
    p = sub.add_parser("selftest")
    p.add_argument("--count", type=int, default=200)
    p.add_argument("--seed", type=int, default=1)
    a = ap.parse_args(argv[1:])
    if a.cmd == "selftest":
        return selftest(a.count, a.seed)
    return {"run": do_run, "report": do_report}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
