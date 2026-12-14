#!/usr/bin/env python3
"""Section 3 solver-independent experiments: valid-assignment shrinkage & DPLL tree pruning.

Evaluates the four textbook Max-SAT classes analyzed in Section 3:
  1. Random d-regular Max-Cut (d = 3, 4, 5, 6, 8)
  2. 2D Toroidal / Grid +-1 Ising Spin Glasses (bipartite, d = 4)
  3. Erdos-Renyi G(n, p) Max-Cut density sweep (sparse -> dense control)
  4. Random Max k-SAT (k = 2 vs k = 3, unweighted vs skewed weights)

Measures:
  - Part A (exact enumeration, n <= 18): |V(C_strict)|, |V(C^+)|, alpha(G_F),
    2^(n - alpha(G_F)), effective exponent log2(|V(C^+)|)/n, and exactness check.
  - Part B (reference pure-Python DPLL with constraint propagation, no objective
    bounds, no CDCL): total search-tree nodes, valid leaves, pruned branches,
    mean pruning depth, and effective branching base (nodes)^(1/n).
"""

from __future__ import annotations

import json
import math
import random
import statistics
import time
from pathlib import Path

import numpy as np


# ---------------------------------------------------------------------------
# Formula representation:
#   clauses: list of (weight: int, lits: tuple[int, ...])
#   literals encoded as 1..n (positive) and -1..-n (negative), 1-indexed vars.
# ---------------------------------------------------------------------------

def graph_regular(n: int, d: int, rng: random.Random) -> list[tuple[int, int]]:
    """Random d-regular simple graph via Steger-Wormald sequential stub pairing."""
    if d >= n or (n * d) % 2:
        raise ValueError("a d-regular graph needs d < n and n*d even")
    while True:
        points = [v for v in range(n) for _ in range(d)]
        edges: set[tuple[int, int]] = set()
        while points:
            for _ in range(100):
                i = rng.randrange(len(points))
                j = rng.randrange(len(points))
                u, v = points[i], points[j]
                if i != j and u != v:
                    e = (u, v) if u < v else (v, u)
                    if e not in edges:
                        break
            else:
                break
            edges.add(e)
            for k in (max(i, j), min(i, j)):
                points[k] = points[-1]
                points.pop()
        if not points:
            return sorted(edges)


def graph_torus_2d(rows: int, cols: int) -> list[tuple[int, int]]:
    edges: set[tuple[int, int]] = set()
    for r in range(rows):
        for c in range(cols):
            u = r * cols + c
            v1 = r * cols + ((c + 1) % cols)
            v2 = ((r + 1) % rows) * cols + c
            for v in (v1, v2):
                if u != v:
                    edges.add((u, v) if u < v else (v, u))
    return sorted(edges)


def graph_gnp(n: int, p: float, rng: random.Random) -> list[tuple[int, int]]:
    return [(i, j) for i in range(n) for j in range(i + 1, n) if rng.random() < p]


def maxcut_to_formula(n: int, edges: list[tuple[int, int]], signs: list[int] | None = None):
    """Unweighted Max-Cut (signs=None) or +-1 Ising spin glass (sign=+1 antiferromagnetic/cut, -1 ferromagnetic/same)."""
    clauses = []
    for idx, (u, v) in enumerate(edges):
        a, b = u + 1, v + 1
        s = 1 if signs is None else signs[idx]
        if s > 0:
            # Prefer u != v: (a v b), (-a v -b)
            clauses.append((1, (a, b)))
            clauses.append((1, (-a, -b)))
        else:
            # Prefer u == v: (a v -b), (-a v b)
            clauses.append((1, (a, -b)))
            clauses.append((1, (-a, b)))
    return clauses


def random_maxksat(n: int, m: int, k: int, rng: random.Random, weight_mode: str = "unit"):
    """Random Max k-SAT: m clauses of k distinct vars with uniform signs; duplicate clauses merge weights."""
    merged: dict[tuple[int, ...], int] = {}
    for _ in range(m):
        vs = rng.sample(range(1, n + 1), k)
        lits = tuple(sorted((v if rng.random() < 0.5 else -v for v in vs), key=lambda x: abs(x)))
        if weight_mode == "unit":
            w = 1
        elif weight_mode == "geom":
            # Skewed powers of two: 1, 2, 4, 8, 16
            w = 1 << rng.randrange(5)
        elif weight_mode == "unif10":
            w = rng.randint(1, 10)
        else:
            raise ValueError(weight_mode)
        merged[lits] = merged.get(lits, 0) + w
    return [(w, lits) for lits, w in merged.items()]


def interaction_edges(n: int, clauses) -> list[tuple[int, int]]:
    edges: set[tuple[int, int]] = set()
    for _, lits in clauses:
        vs = [abs(l) - 1 for l in lits]
        for i in range(len(vs)):
            for j in range(i + 1, len(vs)):
                a, b = vs[i], vs[j]
                edges.add((a, b) if a < b else (b, a))
    return sorted(edges)


def exact_alpha(n: int, edges: list[tuple[int, int]]) -> tuple[int, list[int]]:
    """Exact maximum independent set size and witness vertices via max-degree branching."""
    adj = [0] * n
    for a, b in edges:
        adj[a] |= 1 << b
        adj[b] |= 1 << a
    best_mask = 0
    best_sz = 0

    def rec(cand: int, chosen: int, sz: int):
        nonlocal best_mask, best_sz
        if cand == 0:
            if sz > best_sz:
                best_sz = sz
                best_mask = chosen
            return
        if sz + cand.bit_count() <= best_sz:
            return
        # Pick vertex in cand with maximum degree inside cand
        best_v = -1
        best_deg = -1
        tmp = cand
        while tmp:
            lsb = tmp & -tmp
            v = lsb.bit_length() - 1
            deg = (adj[v] & cand).bit_count()
            if deg > best_deg:
                best_deg = deg
                best_v = v
            tmp ^= lsb
        v_bit = 1 << best_v
        rec(cand & ~v_bit & ~adj[best_v], chosen | v_bit, sz + 1)
        if best_deg > 0:
            rec(cand & ~v_bit, chosen, sz)

    rec((1 << n) - 1, 0, 0)
    iset = [v for v in range(n) if (best_mask >> v) & 1]
    return best_sz, iset


def preferred_literals(n: int, clauses, force_pos: bool = False) -> list[int]:
    """Preferred literal per variable (0-indexed): +1 for positive v, -1 for negative ~v."""
    if force_pos:
        return [1] * n
    w_pos = [0] * n
    w_neg = [0] * n
    for w, lits in clauses:
        for l in lits:
            if l > 0:
                w_pos[l - 1] += w
            else:
                w_neg[-l - 1] += w
    return [1 if w_pos[v] >= w_neg[v] else -1 for v in range(n)]


# ---------------------------------------------------------------------------
# Part A: Exact vectorized enumeration over all 2^n assignments (n <= 20)
# ---------------------------------------------------------------------------

def exact_enum_counts(n: int, clauses, prefs: list[int]):
    """Return (strict_cnt, both_cnt, opt_all, opt_both)."""
    N = 1 << n
    X = ((np.arange(N, dtype=np.uint32)[:, None] >> np.arange(n, dtype=np.uint32)) & 1).astype(np.bool_)

    # Total score sat_F(x) and per-variable local gain(l_v; y)
    sat_total = np.zeros(N, dtype=np.int64)
    # Build incident clause lists
    inc_pos: list[list[tuple[int, tuple[int, ...]]]] = [[] for _ in range(n)]
    inc_neg: list[list[tuple[int, tuple[int, ...]]]] = [[] for _ in range(n)]
    for w, lits in clauses:
        cl_sat = np.zeros(N, dtype=np.bool_)
        for l in lits:
            v = abs(l) - 1
            lit_val = X[:, v] if l > 0 else ~X[:, v]
            cl_sat |= lit_val
            if l > 0:
                inc_pos[v].append((w, lits))
            else:
                inc_neg[v].append((w, lits))
        sat_total += w * cl_sat.astype(np.int64)

    strict_ok = np.ones(N, dtype=np.bool_)
    nonstrict_ok = np.ones(N, dtype=np.bool_)

    for v in range(n):
        pref = prefs[v]
        # preferred literal satisfied mask
        pref_sat = X[:, v] if pref > 0 else ~X[:, v]
        fav_clauses = inc_pos[v] if pref > 0 else inc_neg[v]
        opp_clauses = inc_neg[v] if pref > 0 else inc_pos[v]
        w_opp = sum(w for w, _ in opp_clauses)
        phi = np.zeros(N, dtype=np.int64)
        for w, lits in fav_clauses:
            # 1[y |= not R(c, l_v)] -> all other lits false
            rest_sat = np.zeros(N, dtype=np.bool_)
            for l in lits:
                if abs(l) - 1 == v:
                    continue
                rest_sat |= X[:, abs(l) - 1] if l > 0 else ~X[:, abs(l) - 1]
            phi += w * (~rest_sat).astype(np.int64)
        for w, lits in opp_clauses:
            # 1[y |= R(c, ~l_v)] -> some other lit true
            rest_sat = np.zeros(N, dtype=np.bool_)
            for l in lits:
                if abs(l) - 1 == v:
                    continue
                rest_sat |= X[:, abs(l) - 1] if l > 0 else ~X[:, abs(l) - 1]
            phi += w * rest_sat.astype(np.int64)
        # C(l_v): pref_sat == 0 => phi < w_opp
        strict_ok &= pref_sat | (phi < w_opp)
        # C'(l_v): pref_sat == 1 => phi >= w_opp
        nonstrict_ok &= (~pref_sat) | (phi >= w_opp)

    both_ok = strict_ok & nonstrict_ok
    opt_all = int(sat_total.max())
    opt_both = int(sat_total[both_ok].max())
    assert opt_all == opt_both, f"EXACTNESS VIOLATION: {opt_all} vs {opt_both}"
    return int(strict_ok.sum()), int(both_ok.sum()), opt_all


# ---------------------------------------------------------------------------
# Part B: Reference pure-Python DPLL with pruning-constraint propagation
# ---------------------------------------------------------------------------

def run_dpll_pruning(
    n: int,
    clauses,
    prefs: list[int],
    mode: str = "both",       # "none" | "strict" | "both"
    order: list[int] | None = None,
    node_cap: int = 2_000_000,
):
    """Minimal solver-independent DPLL checking C(l_v) [and C'(l_v)] with propagation.

    No objective bounds, no clause learning: purely measures search-tree shrinkage
    due to pruning constraints alone.
    """
    # Per-variable constraints:
    #   C(l_v):  pref_val==0 => phi_pref < W_opp  (forbid pref_val=0 when phi_lo >= W_opp)
    #   C'(l_v): pref_val==1 => phi_opp <= W_pref (forbid pref_val=1 when phi_opp_lo > W_pref)
    pref_val = [1 if prefs[v] > 0 else 0 for v in range(n)]
    fav_cls: list[list[tuple[int, tuple[tuple[int, int], ...]]]] = [[] for _ in range(n)]
    opp_cls: list[list[tuple[int, tuple[tuple[int, int], ...]]]] = [[] for _ in range(n)]
    w_fav = [0] * n
    w_opp = [0] * n
    # Variable-to-affected-constraints adjacency (when var u is assigned, which constraints v need re-check)
    watchers: list[set[int]] = [set() for _ in range(n)]

    for w, lits in clauses:
        for l in lits:
            v = abs(l) - 1
            rest = tuple((abs(q) - 1, 1 if q > 0 else 0) for q in lits if abs(q) - 1 != v)
            is_fav = (l > 0 and pref_val[v] == 1) or (l < 0 and pref_val[v] == 0)
            if is_fav:
                fav_cls[v].append((w, rest))
                w_fav[v] += w
            else:
                opp_cls[v].append((w, rest))
                w_opp[v] += w
            watchers[v].add(v)
            for u, _ in rest:
                watchers[u].add(v)

    watch_list = [sorted(s) for s in watchers]
    if order is None:
        # Static max-degree ordering (highest interaction degree first)
        deg = [len(s) - 1 for s in watchers]
        order = sorted(range(n), key=lambda v: (-deg[v], v))

    use_strict = mode in ("strict", "both")
    use_nonstrict = mode == "both"

    assign = [-1] * n
    nodes = 0
    leaves = 0
    pruned = 0
    prune_depth_sum = 0
    propagations = 0
    capped = False

    def check_var(v: int) -> int:
        """Return 0=ok, 1=force pref_val[v], 2=force 1-pref_val[v], -1=conflict."""
        # Lower bound on phi_pref (clauses locked in favoring pref_val[v]):
        #   fav clause locked in iff ALL rest lits falsified
        #   opp clause locked in iff ANY rest lit satisfied
        # Lower bound on phi_opp (clauses locked in favoring 1-pref_val[v]):
        #   opp clause locked in iff ALL rest lits falsified
        #   fav clause locked in iff ANY rest lit satisfied
        phi_pref_lo = 0
        phi_opp_lo = 0
        for w, rest in fav_cls[v]:
            any_true = False
            all_false = True
            for u, req in rest:
                au = assign[u]
                if au == -1:
                    all_false = False
                elif au == req:
                    any_true = True
                    all_false = False
                    break
            if all_false:
                phi_pref_lo += w
            elif any_true:
                phi_opp_lo += w
        for w, rest in opp_cls[v]:
            any_true = False
            all_false = True
            for u, req in rest:
                au = assign[u]
                if au == -1:
                    all_false = False
                elif au == req:
                    any_true = True
                    all_false = False
                    break
            if any_true:
                phi_pref_lo += w
            elif all_false:
                phi_opp_lo += w

        pv = pref_val[v]
        av = assign[v]
        if use_strict and phi_pref_lo >= w_opp[v]:
            if av == 1 - pv:
                return -1
            if av == -1:
                return 1
        if use_nonstrict and phi_opp_lo > w_fav[v]:
            if av == pv:
                return -1
            if av == -1:
                return 2
        return 0

    def propagate(changed: list[int], trail: list[int]) -> bool:
        nonlocal propagations
        if not use_strict:
            return True
        queue = list(changed)
        seen_check: set[int] = set()
        while queue:
            u = queue.pop()
            for v in watch_list[u]:
                if v in seen_check:
                    continue
                res = check_var(v)
                if res == -1:
                    return False
                elif res == 1:
                    assign[v] = pref_val[v]
                    trail.append(v)
                    propagations += 1
                    queue.append(v)
                    seen_check.clear()
                elif res == 2:
                    assign[v] = 1 - pref_val[v]
                    trail.append(v)
                    propagations += 1
                    queue.append(v)
                    seen_check.clear()
                else:
                    seen_check.add(v)
        return True

    def undo(trail: list[int], mark: int):
        while len(trail) > mark:
            assign[trail.pop()] = -1

    trail: list[int] = []

    # Root propagation (e.g., pure literals / unit-clause domination)
    if use_strict:
        for v in range(n):
            res = check_var(v)
            if res == -1:
                return dict(nodes=1, leaves=0, pruned=1, mean_prune_depth=0.0, propagations=propagations, capped=False)
            elif res == 1:
                assign[v] = pref_val[v]
                trail.append(v)
                propagations += 1
            elif res == 2:
                assign[v] = 1 - pref_val[v]
                trail.append(v)
                propagations += 1
        if trail and not propagate(list(trail), trail):
            return dict(nodes=1, leaves=0, pruned=1, mean_prune_depth=0.0, propagations=propagations, capped=False)

    def dfs(pos: int, depth: int):
        nonlocal nodes, leaves, pruned, prune_depth_sum, capped
        nodes += 1
        if nodes >= node_cap:
            capped = True
            return
        while pos < n and assign[order[pos]] != -1:
            pos += 1
        if pos == n:
            leaves += 1
            return
        v = order[pos]
        pv = pref_val[v]
        for val in (pv, 1 - pv):
            mark = len(trail)
            assign[v] = val
            trail.append(v)
            if propagate([v], trail):
                dfs(pos + 1, depth + 1)
            else:
                pruned += 1
                prune_depth_sum += depth + 1
            undo(trail, mark)
            if capped:
                return

    dfs(0, 0)
    return dict(
        nodes=nodes,
        leaves=leaves,
        pruned=pruned,
        mean_prune_depth=(prune_depth_sum / pruned) if pruned > 0 else 0.0,
        propagations=propagations,
        capped=capped,
    )


def summarize(vals: list[float]) -> tuple[float, float]:
    mean = statistics.mean(vals)
    sd = statistics.stdev(vals) if len(vals) > 1 else 0.0
    return mean, sd


def main():
    t0 = time.monotonic()
    out = {}

    print("=== EXPERIMENT A: EXACT VALID-ASSIGNMENT ENUMERATION (n=18, 20 seeds each) ===")
    # 1. d-regular Max-Cut (n=18, d=3,4,5,6,8)
    print("\n[A1] Random d-regular Max-Cut (n=18, 2^18 = 262,144):")
    a1 = []
    for d in (3, 4, 5, 6, 8):
        als, scs, bcs, exps = [], [], [], []
        for seed in range(1, 21):
            rng = random.Random(1000 * d + seed)
            edges = graph_regular(18, d, rng)
            al, _ = exact_alpha(18, edges)
            cls = maxcut_to_formula(18, edges)
            sc, bc, _ = exact_enum_counts(18, cls, [1] * 18)
            assert bc <= (1 << (18 - al))
            als.append(al); scs.append(sc); bcs.append(bc)
            exps.append(math.log2(max(bc, 1)) / 18.0)
        row = dict(
            d=d, n=18,
            alpha_mean=statistics.mean(als),
            bound_mean=statistics.mean([1 << (18 - a) for a in als]),
            strict_mean=statistics.mean(scs), strict_sd=statistics.stdev(scs),
            both_mean=statistics.mean(bcs), both_sd=statistics.stdev(bcs),
            both_min=min(bcs), both_max=max(bcs),
            eff_exp=statistics.mean(exps),
        )
        a1.append(row)
        print(f"  d={d}: alpha={row['alpha_mean']:.2f} | bound={row['bound_mean']:7.1f} | strict={row['strict_mean']:8.1f} | both={row['both_mean']:6.1f} +- {row['both_sd']:5.1f} (eff base 2^{row['eff_exp']:.3f} = {2**row['eff_exp']:.3f}^n)")
    out["A1_regular_enum"] = a1

    # 2. 2D Torus +-1 Ising Spin Glass (4x4, n=16, d=4, bipartite alpha=8)
    print("\n[A2] 2D Torus 4x4 (n=16, 2^16 = 65,536, alpha=8, bound=256):")
    edges_4x4 = graph_torus_2d(4, 4)
    al16, _ = exact_alpha(16, edges_4x4)
    # Unweighted Max-Cut on 4x4 torus
    sc_u, bc_u, _ = exact_enum_counts(16, maxcut_to_formula(16, edges_4x4), [1] * 16)
    print(f"  Unweighted Max-Cut: alpha={al16} | strict={sc_u} | both={bc_u} (2^{math.log2(bc_u)/16:.3f}n)")
    # +-1 Ising on 4x4 torus (20 seeds)
    scs, bcs, exps = [], [], []
    for seed in range(1, 21):
        rng = random.Random(2000 + seed)
        signs = [1 if rng.random() < 0.5 else -1 for _ in edges_4x4]
        cls = maxcut_to_formula(16, edges_4x4, signs)
        sc, bc, _ = exact_enum_counts(16, cls, [1] * 16)
        assert bc <= (1 << (16 - al16))
        scs.append(sc); bcs.append(bc); exps.append(math.log2(max(bc, 1)) / 16.0)
    a2 = dict(
        n=16, alpha=al16, bound=1 << (16 - al16),
        unw_strict=sc_u, unw_both=bc_u,
        ising_strict_mean=statistics.mean(scs),
        ising_both_mean=statistics.mean(bcs), ising_both_sd=statistics.stdev(bcs),
        ising_both_min=min(bcs), ising_both_max=max(bcs),
        ising_eff_exp=statistics.mean(exps),
    )
    print(f"  +-1 Ising (20 seeds): strict={a2['ising_strict_mean']:.1f} | both={a2['ising_both_mean']:.1f} +- {a2['ising_both_sd']:.1f} (eff base {2**a2['ising_eff_exp']:.3f}^n)")
    out["A2_torus4x4_enum"] = a2

    # 3. G(n, p) Max-Cut density sweep (n=18, 20 seeds each)
    print("\n[A3] Erdos-Renyi G(n, p) Max-Cut density sweep (n=18, 2^18 = 262,144):")
    a3 = []
    for target_d in (2.0, 3.0, 4.0, 6.0, 8.5, 12.0, 14.0):
        p = target_d / 17.0
        als, scs, bcs, exps, degs = [], [], [], [], []
        for seed in range(1, 21):
            rng = random.Random(int(3000 + target_d * 100 + seed))
            edges = graph_gnp(18, p, rng)
            al, _ = exact_alpha(18, edges)
            cls = maxcut_to_formula(18, edges)
            sc, bc, _ = exact_enum_counts(18, cls, [1] * 18)
            assert bc <= (1 << (18 - al))
            als.append(al); scs.append(sc); bcs.append(bc)
            exps.append(math.log2(max(bc, 1)) / 18.0)
            degs.append(2.0 * len(edges) / 18.0)
        row = dict(
            p=p, target_d=target_d, actual_d=statistics.mean(degs),
            alpha_mean=statistics.mean(als),
            bound_mean=statistics.mean([1 << (18 - a) for a in als]),
            strict_mean=statistics.mean(scs),
            both_mean=statistics.mean(bcs), both_sd=statistics.stdev(bcs),
            eff_exp=statistics.mean(exps),
        )
        a3.append(row)
        print(f"  p={p:.3f} (avg d={row['actual_d']:4.1f}): alpha={row['alpha_mean']:4.2f} | bound={row['bound_mean']:8.1f} | strict={row['strict_mean']:8.1f} | both={row['both_mean']:7.1f} +- {row['both_sd']:6.1f} ({2**row['eff_exp']:.3f}^n)")
    out["A3_gnp_enum"] = a3

    # 4. Random Max k-SAT (n=18, k=2 vs k=3, m/n in {2, 4, 6}, unit vs geom weights, 20 seeds each)
    print("\n[A4] Random Max k-SAT (n=18, 2^18 = 262,144, 20 seeds each):")
    a4 = []
    for k in (2, 3):
        for ratio in (2, 4, 6):
            for wmode in ("unit", "geom"):
                m = 18 * ratio
                als, scs, bcs, exps = [], [], [], []
                for seed in range(1, 21):
                    rng = random.Random(4000 + 100 * k + 10 * ratio + (50 if wmode == "geom" else 0) + seed)
                    cls = random_maxksat(18, m, k, rng, wmode)
                    edges = interaction_edges(18, cls)
                    al, _ = exact_alpha(18, edges)
                    prefs = preferred_literals(18, cls, force_pos=False)
                    sc, bc, _ = exact_enum_counts(18, cls, prefs)
                    assert bc <= (1 << (18 - al))
                    als.append(al); scs.append(sc); bcs.append(bc)
                    exps.append(math.log2(max(bc, 1)) / 18.0)
                row = dict(
                    k=k, ratio=ratio, wmode=wmode, n=18, m=m,
                    alpha_mean=statistics.mean(als),
                    bound_mean=statistics.mean([1 << (18 - a) for a in als]),
                    strict_mean=statistics.mean(scs),
                    both_mean=statistics.mean(bcs), both_sd=statistics.stdev(bcs),
                    eff_exp=statistics.mean(exps),
                )
                a4.append(row)
                print(f"  k={k} m/n={ratio} {wmode:4s}: alpha={row['alpha_mean']:4.2f} | bound={row['bound_mean']:8.1f} | strict={row['strict_mean']:8.1f} | both={row['both_mean']:8.1f} +- {row['both_sd']:7.1f} ({2**row['eff_exp']:.3f}^n)")
    out["A4_maxksat_enum"] = a4

    print("\n=== EXPERIMENT B: REFERENCE DPLL SEARCH-TREE SHRINKAGE (PURE PYTHON) ===")
    # B1. d-regular Max-Cut at n=24 (2^24 = 16.78M leaves without constraints; 10 seeds)
    print("\n[B1] Random d-regular Max-Cut DPLL (n=24, plain leaves = 16,777,216, 10 seeds):", flush=True)
    b1 = []
    for d in (3, 4, 5, 6, 8, 10):
        nds_b, lvs_b, pdep_b, bases_b, caps = [], [], [], [], 0
        for seed in range(1, 11):
            rng = random.Random(5000 + 100 * d + seed)
            edges = graph_regular(24, d, rng)
            cls = maxcut_to_formula(24, edges)
            rb = run_dpll_pruning(24, cls, [1] * 24, mode="both")
            nds_b.append(rb["nodes"]); lvs_b.append(rb["leaves"]); pdep_b.append(rb["mean_prune_depth"])
            bases_b.append(rb["nodes"] ** (1.0 / 24.0))
            caps += int(rb["capped"])
        row = dict(
            d=d, n=24, capped=caps,
            nodes_mean=statistics.mean(nds_b), nodes_sd=statistics.stdev(nds_b),
            leaves_mean=statistics.mean(lvs_b), leaves_sd=statistics.stdev(lvs_b),
            prune_depth=statistics.mean(pdep_b),
            eff_base=statistics.mean(bases_b),
        )
        b1.append(row)
        print(f"  d={d:2d}: nodes={row['nodes_mean']:10.1f} +- {row['nodes_sd']:8.1f} | leaves={row['leaves_mean']:8.1f} | prune_depth={row['prune_depth']:5.2f}/24 | base={row['eff_base']:.3f}^n (cap={caps})", flush=True)
    out["B1_regular_dpll"] = b1

    # B2. 2D Torus +-1 Ising Spin Glasses: 4x4 (n=16), 4x6 (n=24), 6x6 (n=36) (10 seeds each)
    print("\n[B2] 2D Torus +-1 Ising Spin Glasses DPLL (10 seeds each):")
    b2 = []
    for rows, cols in [(4, 4), (4, 6), (6, 6)]:
        n = rows * cols
        edges = graph_torus_2d(rows, cols)
        # Bipartite independent set order: assign V \ I (parity 0) before I (parity 1)
        vi_order = [r * cols + c for r in range(rows) for c in range(cols) if (r + c) % 2 == 0] + \
                   [r * cols + c for r in range(rows) for c in range(cols) if (r + c) % 2 == 1]
        for ord_name, ord_list in [("row-major", list(range(n))), ("V\\I first", vi_order)]:
            nds, lvs, pdeps, bases = [], [], [], []
            for seed in range(1, 11):
                rng = random.Random(6000 + 100 * n + seed)
                signs = [1 if rng.random() < 0.5 else -1 for _ in edges]
                cls = maxcut_to_formula(n, edges, signs)
                rb = run_dpll_pruning(n, cls, [1] * n, mode="both", order=ord_list)
                nds.append(rb["nodes"]); lvs.append(rb["leaves"]); pdeps.append(rb["mean_prune_depth"])
                bases.append(rb["nodes"] ** (1.0 / n))
            row = dict(
                grid=f"{rows}x{cols}", n=n, order=ord_name,
                plain_leaves=1 << n, bound=1 << (n // 2),
                nodes_mean=statistics.mean(nds), nodes_sd=statistics.stdev(nds),
                leaves_mean=statistics.mean(lvs), leaves_sd=statistics.stdev(lvs),
                prune_depth=statistics.mean(pdeps),
                eff_base=statistics.mean(bases),
            )
            b2.append(row)
            print(f"  {rows}x{cols} (n={n:2d}, bound={row['bound']:6d}) [{ord_name:9s}]: nodes={row['nodes_mean']:9.1f} +- {row['nodes_sd']:7.1f} | leaves={row['leaves_mean']:7.1f} | prune_depth={row['prune_depth']:5.2f}/{n} | base={row['eff_base']:.3f}^n")
    out["B2_torus_dpll"] = b2

    # B3. G(n, p) Max-Cut density sweep DPLL (n=22, plain leaves = 4,194,304, 10 seeds)
    print("\n[B3] Erdos-Renyi G(n, p) Max-Cut DPLL sweep (n=22, plain leaves = 4,194,304, 10 seeds):")
    b3 = []
    for target_d in (3.0, 4.0, 6.0, 8.0, 10.5, 14.0):
        p = target_d / 21.0
        nds, lvs, pdeps, bases, degs = [], [], [], [], []
        for seed in range(1, 11):
            rng = random.Random(int(7000 + target_d * 100 + seed))
            edges = graph_gnp(22, p, rng)
            cls = maxcut_to_formula(22, edges)
            rb = run_dpll_pruning(22, cls, [1] * 22, mode="both")
            nds.append(rb["nodes"]); lvs.append(rb["leaves"]); pdeps.append(rb["mean_prune_depth"])
            bases.append(rb["nodes"] ** (1.0 / 22.0)); degs.append(2.0 * len(edges) / 22.0)
        row = dict(
            p=p, target_d=target_d, actual_d=statistics.mean(degs), n=22,
            nodes_mean=statistics.mean(nds), nodes_sd=statistics.stdev(nds),
            leaves_mean=statistics.mean(lvs), leaves_sd=statistics.stdev(lvs),
            prune_depth=statistics.mean(pdeps),
            eff_base=statistics.mean(bases),
        )
        b3.append(row)
        print(f"  p={p:.3f} (avg d={row['actual_d']:4.1f}): nodes={row['nodes_mean']:10.1f} +- {row['nodes_sd']:8.1f} | leaves={row['leaves_mean']:8.1f} | prune_depth={row['prune_depth']:5.2f}/22 | base={row['eff_base']:.3f}^n")
    out["B3_gnp_dpll"] = b3

    # B4. Random Max k-SAT DPLL (n=22, k=2 vs k=3, m/n=4, unit vs geom, 10 seeds)
    print("\n[B4] Random Max k-SAT DPLL (n=22, m/n=4, plain leaves = 4,194,304, 10 seeds):")
    b4 = []
    for k in (2, 3):
        for wmode in ("unit", "geom"):
            nds, lvs, pdeps, bases = [], [], [], []
            for seed in range(1, 11):
                rng = random.Random(8000 + 100 * k + (50 if wmode == "geom" else 0) + seed)
                cls = random_maxksat(22, 22 * 4, k, rng, wmode)
                prefs = preferred_literals(22, cls, force_pos=False)
                rb = run_dpll_pruning(22, cls, prefs, mode="both")
                nds.append(rb["nodes"]); lvs.append(rb["leaves"]); pdeps.append(rb["mean_prune_depth"])
                bases.append(rb["nodes"] ** (1.0 / 22.0))
            row = dict(
                k=k, ratio=4, wmode=wmode, n=22,
                nodes_mean=statistics.mean(nds), nodes_sd=statistics.stdev(nds),
                leaves_mean=statistics.mean(lvs), leaves_sd=statistics.stdev(lvs),
                prune_depth=statistics.mean(pdeps),
                eff_base=statistics.mean(bases),
            )
            b4.append(row)
            print(f"  k={k} m/n=4 {wmode:4s}: nodes={row['nodes_mean']:10.1f} +- {row['nodes_sd']:8.1f} | leaves={row['leaves_mean']:8.1f} | prune_depth={row['prune_depth']:5.2f}/22 | base={row['eff_base']:.3f}^n")
    out["B4_maxksat_dpll"] = b4

    out_path = Path("solver/results/sec3_pruning_behavior.json")
    out_path.write_text(json.dumps(out, indent=2) + "\n")
    print(f"\nSaved {out_path} in {time.monotonic() - t0:.2f}s")


if __name__ == "__main__":
    main()
