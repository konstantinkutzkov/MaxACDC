"""Tests of the grid tools/analysis/c13_grid.py (C13, step 6).

Run from solver/:  python3 -m unittest discover -s tools/tests
"""

from __future__ import annotations

import csv
import random
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "analysis"))

import c13_grid as G  # noqa: E402

STDOUT = """c Git Commit Hash:715f5a9
c conflicts             : 5477 (1510.03 /sec)
c decisions             : 7839 (0.00% random) (2160.00 /sec)
c propagations          : 229099 (63200.00 /sec)
c lk_ticks              : 1.1000e+09
c s_ticks               : 1.8131e+06
c ticks                 : 5.1951e+07
c nbLK: 7409, nbSuccLK: 5136(69.32%), nbLKup: 125579726(2560.66%), hardens 19157 (fixed 2630023), dynVars 0
o 90
o 78
c acdc-fixed {"checks": 55926, "forced": 14124, "conflicts": 222, "lk_calls": 7408, "lk_contras": 333302, "lk_contras_used": 20467, "lk_ub_cuts": 4968, "lk_updates": 5020876, "lk_checks": 141940, "lk_explained": 155023}
s OPTIMUM FOUND
"""

STDERR = """        2.17 real         2.15 user         0.01 sys
             5947392  maximum resident set size
         20692023772  instructions retired
          8364881310  cycles elapsed
"""


class ParseTest(unittest.TestCase):
    def test_parse_run(self):
        r = G.parse_run(STDOUT, STDERR)
        self.assertEqual((r["instructions"], r["cycles"], r["rss"]), (20692023772, 8364881310, 5947392))
        self.assertEqual((r["real"], r["user"]), (2.17, 2.15))
        self.assertEqual((r["conflicts"], r["decisions"], r["propagations"]), (5477, 7839, 229099))
        self.assertEqual(r["optimum"], 78)  # the last o line
        self.assertEqual((r["lookaheads"], r["successful_lookaheads"]), (7409, 5136))
        self.assertEqual(r["status"], "ok")
        self.assertEqual((r["lk_calls"], r["lk_contras_used"], r["lk_ub_cuts"], r["pc_checks"]), (7408, 20467, 4968, 55926))
        self.assertEqual(r["commit"], "715f5a9")

    def test_a_run_without_the_lookahead_counters(self):
        r = G.parse_run(STDOUT.replace("c acdc-fixed", "c other"), STDERR)
        self.assertEqual(r["lk_calls"], "")

    def test_a_run_that_did_not_answer(self):
        r = G.parse_run("c conflicts : 3 (1 /sec)\n", "")
        self.assertEqual((r["status"], r["instructions"]), ("no answer", ""))


class ReportTest(unittest.TestCase):
    def test_ratio_of_medians(self):
        rng = random.Random(1)
        same = [10.0, 11.0, 9.0, 10.5, 9.5, 10.2, 9.8, 10.1, 9.9, 10.3]
        r, lo, hi = G.ratio_ci(same, same, rng)
        self.assertAlmostEqual(r, 1.0)
        self.assertTrue(lo <= 1 <= hi)
        half = [x / 2 for x in same]
        r, lo, hi = G.ratio_ci(half, same, rng)
        self.assertAlmostEqual(r, 0.5)
        self.assertTrue(hi < 1)  # clearly below 1

    def test_quartiles(self):
        self.assertEqual(G.quartiles([1, 2, 3, 4, 5, 6, 7, 8]), (3, 7))


class RunTest(unittest.TestCase):
    def test_what_is_left_to_run(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "g.csv"
            with open(path, "w", newline="") as f:
                w = csv.DictWriter(f, fieldnames=G.COLUMNS)
                w.writeheader()
                for seed in (1, 2):
                    w.writerow({"instance": "pm1s_80.1", "config": "plain", "seed": seed, "status": "ok"})
            binary = Path(d) / "fake"
            binary.write_bytes(b"x")
            args = G.argparse.Namespace(seeds=2, seed_start=1, jobs=1, timeout=10, csv=str(path), binary=str(binary),
                                        instances=["pm1s_80.1", "gnp-d16_s9"], configs=["plain", "family"], dry_run=True)
            import io
            from contextlib import redirect_stdout

            out = io.StringIO()
            with redirect_stdout(out):
                G.do_run(args)
            # 2 seeds x 2 instances x 2 configurations, less the two rows that are there and the family of gnp-d16_s9
            self.assertIn("4 runs to do (2 are in", out.getvalue())


if __name__ == "__main__":
    unittest.main()
