"""Tests of the per-constraint count (tools/analysis/c25_usefulness.py, C25)."""

import sys
import unittest
from pathlib import Path

import numpy as np

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS / "analysis"))

import c17_inventory as inv  # noqa: E402
import c25_usefulness as U  # noqa: E402


class SizeTest(unittest.TestCase):
    def test_a_4_regular_vertex_is_six_clauses(self):
        # Max-Cut: vertex 1 with the neighbours 2 to 5; each edge gives (1 v u) and (-1 v -u)
        soft = [c for u in (2, 3, 4, 5) for c in ((1, u), (-1, -u))]
        cons = [c for c in inv.setup(5, [], soft)["cons"]["fork"] if not c.void and abs(c.lit) == 1]
        self.assertEqual((U.form_size(cons[0]), U.delay(cons[0])), (6, 2))


class SelectionTest(unittest.TestCase):
    def test_first_fit_by_size_then_variable(self):
        class C:
            def __init__(self, lit):
                self.lit = lit
        cons = [C(1), C(2), C(3), C(4)]
        self.assertEqual(U.kept(cons, [5, 3, 3, 4], 10), ([1, 2, 3], 10))

    def test_greedy_covers_most_per_size(self):
        B = np.array([[1, 0, 1], [1, 0, 0], [0, 1, 0], [0, 1, 0]], dtype=bool)
        self.assertEqual(U.greedy(B, [2, 1, 1], 2, np.ones(4, dtype=bool)), [1, 2])

    def test_spearman_ties_and_constants(self):
        self.assertTrue(np.isnan(U.spearman([4, 4, 4], [1, 2, 3])))
        self.assertAlmostEqual(U.spearman([1, 2, 2, 3], [1, 2, 2, 3]), 1.0)


if __name__ == "__main__":
    unittest.main()
