"""Test of the family count of tools/analysis/c14_families.py (C14, step 2).

Run from solver/:  python3 -m unittest discover -s tools/tests
"""

from __future__ import annotations

import itertools
import random
import sys
import unittest
from math import comb
from pathlib import Path

ANALYSIS = Path(__file__).resolve().parents[1] / "analysis"
sys.path.insert(0, str(ANALYSIS))

from c14_families import family  # noqa: E402


def brute(weights: list[int], bound: int) -> tuple[int, int]:
    """The clauses and literals of the family, by listing every set of terms."""
    clauses = literals = 0
    for r in range(1, len(weights) + 1):
        for s in itertools.combinations(range(len(weights)), r):
            w = sum(weights[i] for i in s)
            if w > bound and all(w - weights[i] <= bound for i in s):  # a minimal set above the bound
                clauses += 1
                literals += r + 1  # the terms and l_v
    return clauses, literals


class FamilyTest(unittest.TestCase):
    def test_against_listing_every_set(self):
        rng = random.Random(5)
        for _ in range(300):
            weights = [rng.randint(1, 4) for _ in range(rng.randint(1, 9))]
            bound = rng.randint(0, sum(weights) - 1)  # a constraint has a bound below the total weight
            self.assertEqual(family(weights, bound), brute(weights, bound), (weights, bound))

    def test_equal_weights(self):
        # C(|T|, b + 1) clauses of b + 2 literals
        for terms, bound in [(3, 1), (4, 1), (8, 3), (17, 6)]:
            self.assertEqual(family([1] * terms, bound), (comb(terms, bound + 1), (bound + 2) * comb(terms, bound + 1)))

    def test_one_heavy_term(self):
        # a term above the bound is a clause of its own (l_v and the term); the sets that contain it are not minimal
        self.assertEqual(family([5, 1, 1], 3), (1, 2))
        self.assertEqual(brute([5, 1, 1], 3), (1, 2))


if __name__ == "__main__":
    unittest.main()
