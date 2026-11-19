#!/usr/bin/env python3
"""C36, step 1 (19 Nov): the model bound of notes/paper.md (section 1), checked by brute force on small graphs; no solver runs.

    python3 -I tools/analysis/c36_models.py [--seed 1]

Unweighted Max-Cut on random d-regular graphs (n up to 18), every vertex preferring 1. For every assignment of the
n vertices: Lemma 2.4''s constraint holds when a vertex at 0 is strictly better there than at 1 (more neighbours at 1
than at 0); the non-strict constraint holds when a vertex at 1 is at least as good there as at 0 (at least as many
neighbours at 0 as at 1). The table counts the assignments that satisfy Lemma 2.4''s constraints alone and both kinds
together, against the bound 2^(n - alpha(G)) of the theorem (alpha: the largest independent set, by brute force), and
checks that the largest cut over the assignments with both kinds is the maximum cut (exactness).
"""
import argparse
import random
import sys

import numpy as np


def regular(n, d, rng):
    """A simple random d-regular graph by the configuration model, rejecting loops and multiple edges."""
    while True:
        stubs = [v for v in range(n) for _ in range(d)]
        rng.shuffle(stubs)
        edges = set()
        ok = True
        for i in range(0, len(stubs), 2):
            a, b = stubs[i], stubs[i + 1]
            if a == b or (min(a, b), max(a, b)) in edges:
                ok = False
                break
            edges.add((min(a, b), max(a, b)))
        if ok:
            return sorted(edges)


def alpha(n, edges):
    """The size of a largest independent set, by branching on a vertex of largest degree."""
    adj = [0] * n
    for a, b in edges:
        adj[a] |= 1 << b
        adj[b] |= 1 << a
    best = 0

    def rec(cand, size):
        nonlocal best
        if cand == 0:
            best = max(best, size)
            return
        if size + bin(cand).count("1") <= best:
            return
        v = max((u for u in range(n) if cand >> u & 1), key=lambda u: bin(adj[u] & cand).count("1"))
        rec(cand & ~(1 << v) & ~adj[v], size + 1)  # v in the set
        if adj[v] & cand:
            rec(cand & ~(1 << v), size)  # v out (useless when v has no neighbour left)

    rec((1 << n) - 1, 0)
    return best


def counts(n, edges):
    A = np.zeros((n, n), dtype=np.int16)
    for a, b in edges:
        A[a, b] = A[b, a] = 1
    deg = A.sum(axis=1)
    X = ((np.arange(1 << n)[:, None] >> np.arange(n)) & 1).astype(np.int16)  # every assignment, one per row
    ones = X @ A  # neighbours at 1
    zeros = deg - ones
    c_ok = (X == 1) | (ones > zeros)  # Lemma 2.4': at 0 only if strictly better there
    ns_ok = (X == 0) | (zeros >= ones)  # the non-strict constraint: at 1 only if at least as good there
    only_c = c_ok.all(axis=1)
    both = only_c & ns_ok.all(axis=1)
    ea, eb = np.array([e[0] for e in edges]), np.array([e[1] for e in edges])
    cut = (X[:, ea] != X[:, eb]).sum(axis=1)
    return int(only_c.sum()), int(both.sum()), int(cut.max()), int(cut[both].max())


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--seed", type=int, default=1)
    a = ap.parse_args(argv[1:])
    rng = random.Random(a.seed)
    print("d  n  alpha  2^n  Lemma 2.4' only  both kinds  bound 2^(n-alpha)  max cut  max cut over both  within bound")
    bad = 0
    for d in (3, 4, 5, 6):
        for n in (12, 14, 16, 18):
            if n * d % 2:
                continue
            edges = regular(n, d, rng)
            al = alpha(n, edges)
            c, b, mc, mb = counts(n, edges)
            ok = b <= 2 ** (n - al) and mb == mc
            bad += not ok
            print(f"{d}  {n}  {al:5d}  {2 ** n:7d}  {c:15d}  {b:10d}  {2 ** (n - al):17d}  {mc:7d}  {mb:17d}  {ok}")
    print("all within the bound, with the maximum cut kept" if bad == 0 else f"{bad} FAILURES")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
