"""Tests of the group search for branching first (tools/analysis/c20_core.py, C20)."""

import itertools
import random
import sys
import unittest
from pathlib import Path

import numpy as np

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS / "analysis"))

import c17_inventory as inv  # noqa: E402
import c20_core as C  # noqa: E402


def random_max2sat(rng, n):
    soft = []
    for _ in range(rng.randint(n, 4 * n)):
        vs = rng.sample(range(1, n + 1), rng.choice((1, 2, 2, 2)))
        soft.append(tuple(v if rng.random() < 0.5 else -v for v in vs))
    return [c for c in inv.setup(n, [], soft)["cons"]["fork"] if not c.void]


class SurvivingTest(unittest.TestCase):
    def test_exact_share_matches_the_inventory(self):
        rng = random.Random(3)
        nprng = np.random.default_rng(3)
        for _ in range(30):
            n = rng.randint(4, 9)
            cons = random_max2sat(rng, n)
            S = rng.sample(range(n), rng.randint(1, n))
            f, _, exact = C.surviving(S, cons, nprng, 1000)
            self.assertTrue(exact)
            left = 0
            for bits in itertools.product((1, -1), repeat=len(S)):
                val = dict(zip(S, bits))
                value = lambda x, val=val: val.get(abs(x) - 1, 0) * (1 if x > 0 else -1)  # noqa: E731
                left += not any(inv.prunes(c, value)[0] for c in cons)
            self.assertAlmostEqual(f, left / 2 ** len(S))


class GrowTest(unittest.TestCase):
    def test_grows_distinct_variables_from_the_seed(self):
        rng = random.Random(5)
        n = 9
        cons = random_max2sat(rng, n)
        W, b = C.weights(cons, n)
        S = C.grow(4, W, b, 7)
        self.assertEqual(S[0], 4)
        self.assertEqual(len(S), 7)
        self.assertEqual(len(set(S)), 7)


if __name__ == "__main__":
    unittest.main()
