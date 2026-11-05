#!/usr/bin/env python3
"""C03: Lemma 2.4' in MaxCDCL's extended formula, checked by brute force on toy
instances (design notes, Section 1).

  python3 tools/analysis/c03_lemma_toys.py [--count 200] [--seed 1]

Two kinds of toy instances, all unweighted, with hard clauses:
- extended: a random formula F with soft clauses of lengths 1-3, and its
  extended formula F^ as MaxCDCL builds it: a variable p_c with p_c <=> c for
  each non-unit soft clause c, so that every soft clause of F^ is a unit;
- native: hard clauses and soft units from the start, with no definitions.

For each literal v of an original variable, the script enumerates all
assignments and checks:
1. (extended) the assignments that satisfy the definitions are exactly the
   extensions of the assignments of F, with the same score;
2. (extended) C(v) in F^ excludes exactly the extensions of the assignments
   that Lemma 2.4' excludes in F;
3. the identity OPT = max(OPT[v=1], OPT[v=0 and C(v)]);
4. Lemma 3.1: for random fixed preferred literals, some optimal assignment
   satisfies the constraints of all variables at once.
It also counts the feasible assignments of the branch v = 0 that C(v)
excludes and, for extended instances, compares with Lemma 2.4' applied
mechanically to F^: single flips of its variables, with the definitions
counted as hard clauses. Exit code 1 if a check fails.
"""

import argparse
import random
import statistics as st
import sys


def masks(lits):
    pos = neg = 0
    for l in lits:
        if l > 0:
            pos |= 1 << (l - 1)
        else:
            neg |= 1 << (-l - 1)
    return pos, neg


def any_true(m, y):
    return bool(y & m[0]) or bool(~y & m[1])


class Formula:
    """Hard clauses, soft clauses (weight 1 each) and n variables, with the
    masks needed for fast evaluation."""

    def __init__(self, n, soft, hard):
        self.n, self.soft, self.hard = n, soft, hard
        self.soft_m = [masks(c) for c in soft]
        self.hard_m = [masks(c) for c in hard]

    def feasible(self, y):
        return all(any_true(m, y) for m in self.hard_m)

    def score(self, y):
        return sum(any_true(m, y) for m in self.soft_m)


def lit_true(l, y):
    return bool((y >> (abs(l) - 1)) & 1) == (l > 0)


class Lemma:
    """Lemma 2.4' for the literal v of F, in F or, with pvar, in F^."""

    def __init__(self, F, v, pvar=None):
        nv = -v
        self.d_v = sum(v in c for c in F.soft)
        self.d_nv = sum(nv in c for c in F.soft)
        self.d1_v = sum(c == (v,) for c in F.soft)
        self.d_terms, self.e_terms = [], []  # masks; a D-term counts if D is all false
        for j, c in enumerate(F.soft):
            if len(c) < 2:
                continue
            if v in c:
                if pvar is not None:
                    self.d_terms.append(masks([pvar[j]]))  # [D = 0] is not p_c
                else:
                    self.d_terms.append(masks([l for l in c if l != v]))
            elif nv in c:
                self.e_terms.append(masks([l for l in c if l != nv]))
        self.blocking = [masks([l for l in c if l != nv]) for c in F.hard if nv in c]

    def excludes(self, y):
        lhs = sum(not any_true(m, y) for m in self.d_terms) + sum(any_true(m, y) for m in self.e_terms)
        blocked = sum(not any_true(m, y) for m in self.blocking)
        return lhs > self.d_nv - self.d1_v - 1 + (self.d_v + 1) * blocked


def random_clause(rng, n, length):
    vs = rng.sample(range(1, n + 1), min(length, n))
    return tuple(v if rng.random() < 0.5 else -v for v in vs)


def random_extended(rng):
    n = rng.randint(3, 5)
    soft = [random_clause(rng, n, rng.choice((2, 2, 3))) for _ in range(rng.randint(2, 12 - n))]
    soft += [random_clause(rng, n, 1) for _ in range(rng.randint(0, n))]
    hard = [random_clause(rng, n, rng.choice((1, 2, 2, 3))) for _ in range(rng.randint(0, n))]
    F = Formula(n, soft, hard)
    hat_soft, defs, pvar, N = [], [], {}, n
    for j, c in enumerate(soft):
        if len(c) == 1:
            hat_soft.append(c)
        else:
            N += 1
            pvar[j] = N
            defs.append((-N,) + c)
            defs += [(N, -u) for u in c]
            hat_soft.append((N,))
    return F, Formula(N, hat_soft, hard + defs), Formula(N, [], defs), pvar


def random_native(rng):
    n = rng.randint(3, 10)
    soft = [random_clause(rng, n, 1) for _ in range(rng.randint(1, 2 * n))]
    hard = [random_clause(rng, n, rng.choice((2, 2, 3, 3, 4))) for _ in range(rng.randint(1, 2 * n))]
    return Formula(n, soft, hard)


def check_identity(G, lemma, v, ys):
    feasible = [y for y in ys if G.feasible(y)]
    if not feasible:
        return True
    best = max(G.score(y) for y in feasible)
    kept = [G.score(y) for y in feasible if lit_true(v, y) or not lemma.excludes(y)]
    return bool(kept) and max(kept) == best


def check_lemma31(G, lemmas, rng, ys):
    """Random preferred literals; is some optimum kept by all constraints?"""
    feasible = [y for y in ys if G.feasible(y)]
    if not feasible:
        return True
    best = max(G.score(y) for y in feasible)
    pref = {var: (var if rng.random() < 0.5 else -var) for var in range(1, G_orig_n(lemmas) + 1)}
    for y in feasible:
        if G.score(y) == best and all(lit_true(pref[var], y) or not lemmas[pref[var]].excludes(y)
                                      for var in pref):
            return True
    return False


def G_orig_n(lemmas):
    return max(abs(v) for v in lemmas)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--count", type=int, default=200, help="instances of each kind")
    parser.add_argument("--seed", type=int, default=1)
    args = parser.parse_args(argv)
    failures = []

    # Extended instances.
    excl_ext, excl_mech, any_ext, any_mech, literals = [], [], 0, 0, 0
    by_degree = {}  # occurrences of the variable in soft clauses -> (C(v), mechanical) shares
    for i in range(args.count):
        rng = random.Random(args.seed * 1000003 + i)
        F, Fh, defs, pvar = random_extended(rng)
        ys = range(1 << Fh.n)
        xs = range(1 << F.n)

        def ext(x):
            y = x
            for j, p in pvar.items():
                if any_true(F.soft_m[j], x):
                    y |= 1 << (p - 1)
            return y

        image = {ext(x): x for x in xs}
        if {y for y in ys if defs.feasible(y)} != set(image) or \
                any(Fh.score(y) != F.score(x) for y, x in image.items()):
            failures.append(f"extended {i}: correspondence")
        lemmas = {}
        for var in range(1, F.n + 1):
            for v in (var, -var):
                literals += 1
                in_F, in_Fh, mech = Lemma(F, v), Lemma(F, v, pvar), Lemma(Fh, v)
                lemmas[v] = in_Fh
                branch = [y for y in ys if Fh.feasible(y) and not lit_true(v, y)]
                excluded = {y for y in branch if in_Fh.excludes(y)}
                expected = {ext(x) for x in xs if F.feasible(x) and not lit_true(v, x) and in_F.excludes(x)}
                if excluded != expected:
                    failures.append(f"extended {i}, literal {v}: C(v) in F^ differs from Lemma 2.4' in F")
                if not check_identity(Fh, in_Fh, v, ys):
                    failures.append(f"extended {i}, literal {v}: identity")
                if not check_identity(Fh, mech, v, ys):
                    failures.append(f"extended {i}, literal {v}: identity of the mechanical version")
                if branch:
                    n_mech = sum(mech.excludes(y) for y in branch)
                    excl_ext.append(len(excluded) / len(branch))
                    excl_mech.append(n_mech / len(branch))
                    any_ext += bool(excluded)
                    any_mech += bool(n_mech)
                    by_degree.setdefault(min(in_F.d_v + in_F.d_nv, 7), []).append(
                        (len(excluded) / len(branch), n_mech / len(branch)))
        if not check_lemma31(Fh, lemmas, rng, ys):
            failures.append(f"extended {i}: no optimum satisfies all constraints")

    print(f"extended: {args.count} instances, {literals} literals")
    print(f"  share of the feasible branch v = 0 excluded, mean: C(v) in F^ {st.mean(excl_ext):.1%}, "
          f"mechanical {st.mean(excl_mech):.1%}")
    print(f"  literals whose constraint excludes something: C(v) in F^ {any_ext / len(excl_ext):.1%}, "
          f"mechanical {any_mech / len(excl_mech):.1%}")
    print("  by the variable's occurrences in soft clauses (7 = 7 or more): literals, C(v) in F^, mechanical")
    for deg in sorted(by_degree):
        rows = by_degree[deg]
        print(f"    {deg}: {len(rows):4d}  {st.mean(r[0] for r in rows):6.1%}  {st.mean(r[1] for r in rows):6.1%}")

    # Native instances.
    excl_nat, any_nat, literals = [], 0, 0
    for i in range(args.count):
        rng = random.Random(args.seed * 2000003 + i)
        G = random_native(rng)
        ys = range(1 << G.n)
        lemmas = {}
        for var in range(1, G.n + 1):
            for v in (var, -var):
                literals += 1
                lemma = Lemma(G, v)
                lemmas[v] = lemma
                if not check_identity(G, lemma, v, ys):
                    failures.append(f"native {i}, literal {v}: identity")
                branch = [y for y in ys if G.feasible(y) and not lit_true(v, y)]
                if branch:
                    n_excl = sum(lemma.excludes(y) for y in branch)
                    excl_nat.append(n_excl / len(branch))
                    any_nat += bool(n_excl)
        if not check_lemma31(G, lemmas, rng, ys):
            failures.append(f"native {i}: no optimum satisfies all constraints")
    print(f"native: {args.count} instances, {literals} literals")
    print(f"  share of the feasible branch v = 0 excluded, mean: {st.mean(excl_nat):.1%}")
    print(f"  literals whose constraint excludes something: {any_nat / len(excl_nat):.1%}")

    print(f"checks: {len(failures)} failures")
    for f in failures[:20]:
        print("  " + f)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
