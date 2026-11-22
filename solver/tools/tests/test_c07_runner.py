"""Test of the runner's pseudo-terminal option (C07, step 3): tools/analysis/c19_dev.py run_one(..., pty_stdout=True).

Run from solver/:  python3 -m unittest discover -s tools/tests

A fake solver prints two o lines 0.6 s apart and never flushes, as WMaxCDCL 2026 does. Through a pipe both lines
arrive at the end, so their stamps are equal; through the pseudo-terminal they arrive when printed.
"""

from __future__ import annotations

import os
import stat
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "analysis"))

import c19_dev as D  # noqa: E402

FAKE = """#!{python}
import time
print("c fake solver")
print("o 10")
time.sleep(0.6)
print("o 5")
time.sleep(0.6)
print("s OPTIMUM FOUND")
print("v 1")
"""


class PseudoTerminal(unittest.TestCase):
    def test_o_lines_arrive_when_printed(self):
        with tempfile.TemporaryDirectory() as tmp:
            fake = Path(tmp) / "fake_solver"
            fake.write_text(FAKE.format(python=sys.executable))
            fake.chmod(fake.stat().st_mode | stat.S_IXUSR)
            inst = Path(tmp) / "inst.wcnf"
            inst.write_text("h 1 0\n")

            def stamps(pty_stdout):
                row = D.run_one(fake, inst, [], 1, 10, pty_stdout=pty_stdout)
                pairs = [p.split(":") for p in row["o_trace"].split()]
                self.assertEqual([c for _, c in pairs], ["10", "5"])
                self.assertEqual(row["best"], 5)
                return [float(t) for t, _ in pairs]

            piped = stamps(False)
            self.assertLess(piped[1] - piped[0], 0.3)
            tty = stamps(True)
            self.assertGreater(tty[1] - tty[0], 0.4)
            self.assertLess(tty[0], 0.5)


if __name__ == "__main__":
    unittest.main()
