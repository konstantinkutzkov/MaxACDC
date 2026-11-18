"""Tests of the counts of a WCNF file in the grids (tools/analysis/c18_grid.py, header_counts; C24)."""

import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS / "analysis"))

import c18_grid as G  # noqa: E402


class HeaderCountsTest(unittest.TestCase):
    def counts(self, text):
        with tempfile.NamedTemporaryFile("w", suffix=".wcnf", delete=False) as fh:
            fh.write(text)
        try:
            return G.header_counts(fh.name)
        finally:
            Path(fh.name).unlink()

    def test_2022_format(self):
        self.assertEqual(self.counts("c x\nh 1 2 0\n1 1 0\n1 -3 0\n"), (3, 1, 2))

    def test_older_format_with_a_top_weight_and_json_comments(self):
        text = "c Standarized\nc{\nc \"nhards\": 2,\nc}\np wcnf 3 4 10\n10 1 2 0\n12 -2 3 0\n1 1 0\n1 -3 0\n"
        self.assertEqual(self.counts(text), (3, 2, 2))


if __name__ == "__main__":
    unittest.main()
