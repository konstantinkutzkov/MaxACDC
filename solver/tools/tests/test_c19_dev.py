"""Tests of the model check of the experiment runners (tools/analysis/c19_dev.py, C21)."""

import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS / "analysis"))

import c19_dev as D  # noqa: E402

# Optimum 1: x1 = 0, x2 = 1, x3 = 1 satisfies the hard clause (x1 or x2) and all soft clauses but (x1).
NEW = "h 1 2 0\n1 1 0\n1 -1 0\n1 3 0\n"
OLD = "p wcnf 3 4 10\n10 1 2 0\n1 1 0\n1 -1 0\n1 3 0\n"


class CheckModelTest(unittest.TestCase):
    def check(self, text, stdout):
        with tempfile.NamedTemporaryFile("w", suffix=".wcnf", delete=False) as fh:
            fh.write(text)
        try:
            return D.check_model(fh.name, stdout)
        finally:
            Path(fh.name).unlink()

    def test_right_model_passes_in_both_formats(self):
        for text in (NEW, OLD):
            self.assertEqual(self.check(text, "o 1\ns OPTIMUM FOUND\nv 011\n"), "")
            self.assertEqual(self.check(text, "o 1\ns OPTIMUM FOUND\nv -1 2 3\n"), "")

    def test_wrong_cost_is_found(self):
        self.assertIn("costs 2", self.check(NEW, "o 1\ns OPTIMUM FOUND\nv 010\n"))

    def test_broken_hard_clause_is_found(self):
        self.assertIn("breaks 1 hard clause", self.check(OLD, "o 1\ns OPTIMUM FOUND\nv 001\n"))

    def test_missing_model_is_found(self):
        self.assertEqual(self.check(NEW, "o 1\ns OPTIMUM FOUND\n"), "no v line or no o line")


if __name__ == "__main__":
    unittest.main()
