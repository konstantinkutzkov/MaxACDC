#!/usr/bin/env python3
"""Generate instances from a seed.

  gen.py maxsat --vars 20 --clauses 80 --lengths 1,2,3 --max-weight 5 \\
                --hard 0.2 --planted --seed 1
  gen.py paper --vars 40 --model biased --seed 1
  gen.py gnp --vars 100 --degree 10 --seed 1
  gen.py maxcut --vertices 60 --graph regular --degree 3 --weights pm1 --seed 1

maxsat:  random weighted partial Max-k-SAT. Each clause takes its length from
         --lengths and has distinct variables and random signs. A fraction
         --hard of the clauses is hard; with --planted, every hard clause is
         satisfied by a hidden random assignment, so the hard clauses are
         satisfiable.
paper:   the paper's random models (unbiased, biased, random_support), from
         make_instance in scripts/verify_dense_max2sat_random_models.py.
gnp:     Max 2-SAT with random signs on G(n, p), p = degree / (n - 1).
maxcut:  a Max-Cut edge list (read it with accusolver --format=maxcut) on G(n, p),
         a random regular graph, or a stochastic block model, with unit, +-1
         or Gaussian integer weights.

The output goes to standard output, or to the file given by -o. Its first
comment line repeats the command. Our generators draw only from
random.Random(seed).random(), whose sequence Python keeps fixed across
versions. make_instance, used by paper, also calls randrange.
"""

from __future__ import annotations

import argparse
import math
import random
import sys
from pathlib import Path

from wcnf import Instance, write_wcnf

REPO = Path(__file__).resolve().parents[2]


def below(rng: random.Random, n: int) -> int:
    """A uniform integer in [0, n)."""
    return min(int(rng.random() * n), n - 1)


def coin(rng: random.Random) -> bool:
    return rng.random() < 0.5


def gen_maxsat(rng, n, m, lengths, max_weight, hard_fraction, planted) -> Instance:
    if n < 1:
        raise ValueError("--vars must be at least 1")
    plant = [coin(rng) for _ in range(n)]
    inst = Instance(num_vars=n)
    for _ in range(m):
        k = min(lengths[below(rng, len(lengths))], n)
        variables: list[int] = []
        while len(variables) < k:
            v = below(rng, n) + 1
            if v not in variables:
                variables.append(v)
        lits = [v if coin(rng) else -v for v in variables]
        is_hard = rng.random() < hard_fraction
        weight = 1 + below(rng, max_weight)
        if is_hard and planted and k > 0:
            if not any((l > 0) == plant[abs(l) - 1] for l in lits):
                i = below(rng, k)
                lits[i] = -lits[i]
        if is_hard:
            inst.hard.append(tuple(lits))
        else:
            inst.soft.append((weight, tuple(lits)))
    return inst


def gen_paper(rng, n, model) -> Instance:
    sys.path.insert(0, str(REPO / "scripts"))
    from verify_dense_max2sat_random_models import make_instance

    clauses, *_ = make_instance(n, model, rng)
    # In make_instance, (u, 1) is the literal x_u and (u, 0) is its negation.
    soft = [(1, tuple(u + 1 if s else -(u + 1) for u, s in clause)) for clause in clauses]
    return Instance(num_vars=n, soft=soft)


def gen_gnp(rng, n, degree) -> Instance:
    p = degree / (n - 1) if n > 1 else 0.0
    inst = Instance(num_vars=n)
    for i in range(1, n + 1):
        for j in range(i + 1, n + 1):
            if rng.random() < p:
                inst.soft.append((1, (i if coin(rng) else -i, j if coin(rng) else -j)))
    return inst


def graph_gnp(rng, n, p) -> list[tuple[int, int]]:
    return [(i, j) for i in range(n) for j in range(i + 1, n) if rng.random() < p]


def graph_regular(rng, n, d, attempts=1000) -> list[tuple[int, int]]:
    """A random d-regular simple graph: pair up the d copies of each vertex,
    rejecting loops and repeated edges, and restart if the pairing gets stuck
    (close to the algorithm of Steger and Wormald)."""
    if d >= n or (n * d) % 2:
        raise ValueError("a d-regular graph on n vertices needs d < n and n*d even")
    for _ in range(attempts):
        points = [v for v in range(n) for _ in range(d)]
        edges: set[tuple[int, int]] = set()
        while points:
            for _ in range(100):
                i, j = below(rng, len(points)), below(rng, len(points))
                u, v = points[i], points[j]
                if i != j and u != v and (min(u, v), max(u, v)) not in edges:
                    break
            else:
                break
            edges.add((min(u, v), max(u, v)))
            for k in sorted((i, j), reverse=True):
                points[k] = points[-1]
                points.pop()
        if not points:
            return sorted(edges)
    raise RuntimeError("no regular graph found; try another seed")


def graph_sbm(rng, n, blocks, p_in, p_out) -> list[tuple[int, int]]:
    """A stochastic block model with blocks of equal size (up to one) and
    vertices assigned to blocks in random order."""
    order = list(range(n))
    for i in range(n - 1, 0, -1):
        j = below(rng, i + 1)
        order[i], order[j] = order[j], order[i]
    block = [0] * n
    for position, v in enumerate(order):
        block[v] = position * blocks // n
    return [(i, j) for i in range(n) for j in range(i + 1, n)
            if rng.random() < (p_in if block[i] == block[j] else p_out)]


def edge_weight(rng, kind: str) -> int:
    if kind == "unit":
        return 1
    if kind == "pm1":
        return 1 if coin(rng) else -1
    # Gaussian with standard deviation 1000, rounded, never 0 (Box-Muller).
    u1, u2 = 1.0 - rng.random(), rng.random()
    w = round(1000 * math.sqrt(-2 * math.log(u1)) * math.cos(2 * math.pi * u2))
    return w if w != 0 else 1


def write_edges(n, edges, out, comment) -> None:
    """Writes an edge list. Both readers skip the leading comment line."""
    out.write(f"c {comment}\n")
    out.write(f"{n} {len(edges)}\n")
    for i, j, w in edges:
        out.write(f"{i + 1} {j + 1} {w}\n")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="kind", required=True)

    p = sub.add_parser("maxsat", help="random weighted partial Max-k-SAT")
    p.add_argument("--vars", type=int, required=True)
    p.add_argument("--clauses", type=int, required=True)
    p.add_argument("--lengths", default="2", help="comma-separated clause lengths, e.g. 1,2,3")
    p.add_argument("--max-weight", type=int, default=1)
    p.add_argument("--hard", type=float, default=0.0, help="fraction of hard clauses")
    p.add_argument("--planted", action="store_true", help="make the hard clauses satisfiable")

    p = sub.add_parser("paper", help="the paper's random models")
    p.add_argument("--vars", type=int, required=True)
    p.add_argument("--model", choices=("unbiased", "biased", "random_support"), required=True)

    p = sub.add_parser("gnp", help="Max 2-SAT with random signs on G(n, p)")
    p.add_argument("--vars", type=int, required=True)
    p.add_argument("--degree", type=float, required=True)

    p = sub.add_parser("maxcut", help="a Max-Cut edge list")
    p.add_argument("--vertices", type=int, required=True)
    p.add_argument("--graph", choices=("gnp", "regular", "sbm"), required=True)
    p.add_argument("--degree", type=float, help="average degree (gnp) or degree (regular)")
    p.add_argument("--blocks", type=int, default=2)
    p.add_argument("--p-in", type=float, default=0.5)
    p.add_argument("--p-out", type=float, default=0.1)
    p.add_argument("--weights", choices=("unit", "pm1", "gauss"), default="unit")

    for p in sub.choices.values():
        p.add_argument("--seed", type=int, required=True)
        p.add_argument("-o", "--output", help="output file (default: standard output)")

    args = parser.parse_args(argv)
    rng = random.Random(args.seed)
    command = "gen.py " + " ".join(sys.argv[1:] if argv is None else argv)
    out = open(args.output, "w") if args.output else sys.stdout
    try:
        if args.kind == "maxcut":
            n = args.vertices
            if args.graph == "gnp":
                if args.degree is None:
                    parser.error("--degree is required for gnp")
                edges = graph_gnp(rng, n, args.degree / (n - 1) if n > 1 else 0.0)
            elif args.graph == "regular":
                if args.degree is None or args.degree != int(args.degree):
                    parser.error("--degree must be an integer for regular")
                edges = graph_regular(rng, n, int(args.degree))
            else:
                edges = graph_sbm(rng, n, args.blocks, args.p_in, args.p_out)
            weighted = [(i, j, edge_weight(rng, args.weights)) for i, j in edges]
            write_edges(n, weighted, out, command)
        else:
            if args.kind == "maxsat":
                lengths = [int(x) for x in args.lengths.split(",")]
                inst = gen_maxsat(rng, args.vars, args.clauses, lengths, args.max_weight,
                                  args.hard, args.planted)
            elif args.kind == "paper":
                inst = gen_paper(rng, args.vars, args.model)
            else:
                inst = gen_gnp(rng, args.vars, args.degree)
            write_wcnf(inst, out, comments=(command,))
    finally:
        if out is not sys.stdout:
            out.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
