"""Tests of the conflict-trail check (tools/analysis/c20_trail.py, C20)."""

import random
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS / "analysis"))

import c17_inventory as inv  # noqa: E402
import c20_trail as T  # noqa: E402


class BrokenTest(unittest.TestCase):
    def test_matches_the_inventory_on_random_max2sat(self):
        rng = random.Random(7)
        for _ in range(40):
            n = rng.randint(3, 9)
            soft = []
            for _ in range(rng.randint(3, 25)):
                vs = rng.sample(range(1, n + 1), rng.choice((1, 2, 2, 2)))
                soft.append(tuple(v if rng.random() < 0.5 else -v for v in vs))
            cons = [c for c in inv.setup(n, [], soft)["cons"]["fork"] if not c.void]
            rows = np.array([[rng.choice((1, -1, 0)) for _ in range(n)] for _ in range(40)], dtype=np.int8)
            for row, got in zip(rows, T.broken(rows, cons)):
                value = lambda x, row=row: int(row[abs(x) - 1]) * (1 if x > 0 else -1)  # noqa: E731
                self.assertEqual(int(got), sum(1 for c in cons if inv.prunes(c, value)[0]))


class TrailTest(unittest.TestCase):
    def test_read_trail(self):
        with tempfile.NamedTemporaryFile("w", suffix=".trail", delete=False) as fh:
            fh.write("1 l 9223372036854775807 3 1.0\n2 p 5 1 ..1\n")
        try:
            kinds, ubs, levels, vals = T.read_trail(fh.name, 3)
        finally:
            Path(fh.name).unlink()
        self.assertEqual(list(kinds), ["l", "p"])
        self.assertEqual(list(ubs), [9223372036854775807, 5])
        self.assertEqual(list(levels), [3, 1])
        self.assertEqual(vals.tolist(), [[1, 0, -1], [0, 0, 1]])


class PhasesTest(unittest.TestCase):
    def test_opening_search_and_after_the_optimum(self):
        # caps 2, 4, 128 that fail, the cap 256 that succeeds (the opening, C24), its first solution 255, a better
        # one, then the final 136
        ubs = np.array([2, 4, 128, 256, 256, 255, 250, 136, 136, 136])
        opening, until, after = T.phases(ubs)
        self.assertEqual(np.nonzero(opening)[0].tolist(), [0, 1, 2, 3, 4])
        self.assertEqual(np.nonzero(until)[0].tolist(), [5, 6])
        self.assertEqual(np.nonzero(after)[0].tolist(), [7, 8, 9])

    def test_no_solution_is_all_opening(self):
        opening, until, after = T.phases(np.array([2, 4, 8, 8]))
        self.assertEqual((int(opening.sum()), int(until.sum()), int(after.sum())), (4, 0, 0))


if __name__ == "__main__":
    unittest.main()
