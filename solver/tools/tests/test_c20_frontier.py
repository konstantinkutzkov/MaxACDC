"""Tests of the frontier runner (tools/analysis/c20_frontier.py, C20)."""

import sys
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS / "analysis"))

import c20_frontier as F  # noqa: E402

REG4 = "data/converted/data/generated/c19/gen-maxcut-reg4-{0}/gen-maxcut-reg4-{0}_s{1}.mc.wcnf"
SBM = "data/converted/data/generated/c19/gen-maxcut-sbm-{0}/gen-maxcut-sbm-{0}_s{1}.mc.wcnf"
RS = "data/generated/c19/gen-random_support-{0}/gen-random_support-{0}_s{1}.wcnf"
GNP = "data/generated/c19/gen-gnp-d16-{0}/gen-gnp-d16-{0}_s{1}.wcnf"


def row(path, status, seed=1):
    return dict(instance=path, seed=str(seed), status=status)


class InstancesTest(unittest.TestCase):
    def test_unsolved_of_the_three_classes_largest_first(self):
        rows = [row(RS.format(90, 1), "timeout"), row(REG4.format(160, 1), "ok"), row(SBM.format(140, 2), "timeout"),
                row(REG4.format(190, 2), "timeout"), row(GNP.format(150, 1), "timeout"),  # not one of the classes
                row(REG4.format(160, 2), "timeout", seed=2)]  # another seed
        self.assertEqual(F.instances(rows), [REG4.format(190, 2), SBM.format(140, 2), RS.format(90, 1)])

    def test_size_and_family(self):
        self.assertEqual(F.size(SBM.format(220, 3)), 220)
        self.assertEqual(F.size(RS.format(90, 1)), 90)
        self.assertEqual(F.family(SBM.format(220, 3)), "gen-maxcut-sbm")
        self.assertEqual(F.family(RS.format(90, 1)), "gen-random_support")


class JobsTest(unittest.TestCase):
    def test_pairs_in_order_skipping_done_and_stored(self):
        a, b, c = REG4.format(190, 1), SBM.format(180, 1), RS.format(90, 1)
        got = F.jobs([a, b, c], done={("rule", a)}, stored={(c, 1): {}})
        self.assertEqual(got, [("maxcdcl", a), ("maxcdcl", b), ("rule", b), ("rule", c)])

    def test_found_at(self):
        self.assertEqual(F.found_at(dict(o_trace="1.50:60 12.25:52")), 12.25)
        self.assertIsNone(F.found_at(dict(o_trace="")))
        self.assertIsNone(F.found_at(None))


if __name__ == "__main__":
    unittest.main()
