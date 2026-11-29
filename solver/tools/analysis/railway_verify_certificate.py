#!/usr/bin/env python3
"""Verify a MaxSAT optimum from an independent set and an integer proof of its maximum size.

From the repository root:
    python3 solver/tools/analysis/railway_verify_certificate.py \
        data/mse/collection/files/085bf43f01b852422f2804e3cfadc3e5.wcnf.xz \
        solver/results/railway_6150_certificate.json.gz

Every soft clause must be a positive unit of weight one, with exactly one per variable.
Every hard clause must forbid a pair of distinct variables from both being true.
In this encoding a feasible assignment has cost |V| minus the size of its independent set.
"""
import argparse
import gzip
import json
import lzma
from itertools import combinations
from pathlib import Path


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read_graph(path):
    edges = set()
    vertices = set()
    opener = lzma.open if path.suffix == ".xz" else open
    with opener(path, "rt") as source:
        for line in source:
            fields = line.split()
            if not fields or fields[0].startswith("c"):
                continue
            if len(fields) == 3 and fields[0] == "1" and fields[-1] == "0":
                v = int(fields[1])
                require(v > 0 and v not in vertices, "expected one positive soft unit per vertex")
                vertices.add(v)
            elif len(fields) == 4 and fields[0] == "h" and fields[-1] == "0":
                u, v = -int(fields[1]), -int(fields[2])
                require(min(u, v) > 0 and u != v, "expected distinct negative hard literals")
                edges.add((u, v))
            else:
                raise ValueError(f"unsupported input line {line.strip()}")
    neighbors = {v: set() for v in vertices}
    for u, v in edges:
        require(u in vertices and v in vertices, "missing unit soft clause on a hard-clause variable")
        neighbors[u].add(v)
        neighbors[v].add(u)
    return neighbors


def verify(path, certificate):
    neighbors = read_graph(path)
    with gzip.open(certificate, "rt") as source:
        cert = json.load(source)

    bits = cert["model_bits"]
    require(isinstance(bits, str) and set(bits) <= {"0", "1"} and len(bits) == len(neighbors),
            "expected one assignment bit per variable in ascending order")
    witness = {v for v, bit in zip(sorted(neighbors), bits) if bit == "1"}
    require(all(neighbors[v].isdisjoint(witness) for v in witness), "witness violates a hard clause")
    cost = len(neighbors) - len(witness)
    require(type(cert["target"]) is int and cert["target"] == cost, "witness has the wrong cost")

    scale = cert["scale"]
    require(type(scale) is int and scale > 0, "invalid denominator")
    groups = []
    for kind, group in cert["groups"]:
        require(group and all(type(v) is int and v in neighbors for v in group), "unknown vertex")
        if kind == "clique":
            require(all(v in neighbors[u] for u, v in combinations(group, 2)), "group is not a clique")
            upper = 1
        elif kind == "odd":
            require(len(group) >= 3 and len(group) % 2 == 1, "expected an odd closed walk")
            require(all(v in neighbors[u] for u, v in zip(group, group[1:] + group[:1])),
                    "missing edge in odd closed walk")
            # Sum x_i + x_(i+1) <= 1 along the walk and round down by integrality.
            upper = len(group) // 2
        else:
            raise ValueError(f"unknown inequality kind {kind}")
        groups.append((group, upper))

    def add_weighted_rows(weights, coverage):
        rhs = 0
        for j, weight in weights:
            require(type(j) is int and 0 <= j < len(groups), "invalid inequality index")
            require(type(weight) is int and weight >= 0, "invalid multiplier")
            group, upper = groups[j]
            rhs += weight * upper
            for v in group:
                coverage[v] += weight
        return rhs

    common_coverage = dict.fromkeys(neighbors, 0)
    common_rhs = add_weighted_rows(cert["common_weights"], common_coverage)

    def upper_bound(node, included, excluded):
        if "vertex" in node:
            v = node["vertex"]
            require(type(v) is int and v in neighbors and v not in included and v not in excluded,
                    "invalid branch variable")
            no_bound, no_leaves = upper_bound(node["no"], included, excluded | {v})
            yes_bound, yes_leaves = upper_bound(node["yes"], included | {v}, excluded | neighbors[v])
            return max(no_bound, yes_bound), no_leaves + yes_leaves

        coverage = common_coverage.copy()
        rhs = common_rhs + add_weighted_rows(node["weights"], coverage)
        # We have sum_v coverage[v]*x_v <= rhs. Substitute the fixed choices,
        # then use x_v <= 1 to raise any remaining coefficient below scale.
        rhs += sum(scale - coverage[v] for v in included)
        rhs += sum(max(0, scale - c) for v, c in coverage.items() if v not in included and v not in excluded)
        return rhs // scale, 1

    max_size, leaves = upper_bound(cert["tree"], set(), set())
    require(max_size == len(witness), "proof bound does not match the feasible assignment")
    print(f"Verified optimum {cost}. Maximum independent set size {max_size}. "
          f"Checked {leaves} proof leaves and {len(groups)} inequalities.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("certificate", type=Path)
    args = parser.parse_args()
    verify(args.input, args.certificate)
