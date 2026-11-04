"""Tests of the experiment runner, with the fake solver in place of msolver."""

import contextlib
import csv
import io
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import run  # noqa: E402

FAKE = Path(__file__).with_name("fake_solver.py")

# The optimum satisfies the 4-clause (cost 1); the fake solver with
# --bug=drop4 ignores it and falsifies it (cost 10).
FOUR = "p wcnf 4 5 100\n10 1 2 3 4 0\n1 -1 0\n1 -2 0\n1 -3 0\n1 -4 0\n"
SMALL = "p wcnf 2 3 100\n100 1 2 0\n1 -1 0\n2 -2 0\n"
UNSAT = "h 1 0\nh -1 0\n1 2 0\n"


class RunnerTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.solver = self.dir / "solver.sh"
        self.solver.write_text(f'#!/bin/sh\nexec "{sys.executable}" "{FAKE}" "$@"\n')
        self.solver.chmod(0o755)
        for name, text in [("four.wcnf", FOUR), ("small.wcnf", SMALL), ("unsat.wcnf", UNSAT)]:
            (self.dir / name).write_text(text)

    def tearDown(self):
        self.tmp.cleanup()

    def grid(self, configs: str, extra: str = "", files: str = "*.wcnf") -> Path:
        path = self.dir / "grid.toml"
        path.write_text(f'name = "test"\ntimeout = 20\n{extra}\n[configs]\n{configs}\n'
                        f'[sets.all]\nfiles = ["{self.dir}/{files}"]\n')
        return path

    def run_grid(self, grid: Path, *args: str) -> tuple[int, list[dict], str]:
        out = self.dir / "out.csv"
        buffer = io.StringIO()
        with contextlib.redirect_stdout(buffer):
            code = run.main([str(grid), "--solver", str(self.solver), "--any-build", "--quiet",
                             "--out", str(out), "--raw", str(self.dir / "raw"), *args])
        with open(out, newline="") as f:
            rows = list(csv.DictReader(f))
        return code, rows, buffer.getvalue()

    def test_grid_writes_one_row_per_run(self):
        code, rows, text = self.run_grid(self.grid('plain = ""\nunknown = "--bug=unknown"\n'))
        self.assertEqual(code, 0, text)
        self.assertEqual(len(rows), 6)
        self.assertEqual(list(rows[0])[:5], ["grid", "set", "instance", "config", "seed"])
        status = {(Path(r["instance"]).name, r["config"]): r["status"] for r in rows}
        self.assertEqual(status["small.wcnf", "plain"], "OPTIMUM FOUND")
        self.assertEqual(status["unsat.wcnf", "plain"], "UNSATISFIABLE")
        self.assertEqual(status["small.wcnf", "unknown"], "UNKNOWN")
        small = next(r for r in rows if r["instance"].endswith("small.wcnf") and r["config"] == "plain")
        self.assertEqual(small["cost"], "1")
        self.assertTrue((self.dir / "raw" / "all").is_dir())
        self.assertIn("all", text)

    def test_timeout_is_recorded_with_statistics(self):
        code, rows, _ = self.run_grid(self.grid('slow = "--bug=sleep"\n', files="small.wcnf"), "--timeout", "1")
        self.assertEqual(code, 0)
        self.assertEqual([r["status"] for r in rows], ["TIMEOUT"])
        self.assertEqual((rows[0]["nodes"], rows[0]["progress"]), ("7", "0.25"))
        self.assertIn("--time-limit=1", rows[0]["options"])

    def test_hung_run_is_killed_after_the_grace_period(self):
        grace, run.GRACE = run.GRACE, 0.5
        try:
            code, rows, _ = self.run_grid(self.grid('hang = "--bug=hang"\n', files="small.wcnf"), "--timeout", "1")
        finally:
            run.GRACE = grace
        self.assertEqual(code, 0)
        self.assertEqual([r["status"] for r in rows], ["TIMEOUT"])
        self.assertEqual(rows[0]["nodes"], "")

    def test_cost_below_the_optimum_fails_the_check(self):
        code, _, text = self.run_grid(self.grid('plain = ""\nlow = "--bug=lowcost"\n', files="small.wcnf"))
        self.assertEqual(code, 1)
        self.assertIn("below the optimum", text)

    def test_different_costs_fail_the_check(self):
        code, _, text = self.run_grid(self.grid('plain = ""\ndrop4 = "--bug=drop4"\n', files="four.wcnf"))
        self.assertEqual(code, 1)
        self.assertIn("costs differ", text)

    def test_known_optimum_is_checked(self):
        (self.dir / "optima.csv").write_text("instance,field,value\nsmall.wcnf,cost,5\nfour.wcnf,,\n")
        grid = self.grid('plain = ""\n', extra=f'optima = "{self.dir}/optima.csv"', files="small.wcnf")
        code, _, text = self.run_grid(grid)
        self.assertEqual(code, 1)
        self.assertIn("known 5", text)

    def test_seeds_apply_to_local_search_configurations(self):
        grid = self.grid('ls = "--ls"\nplain = ""\n', extra="seeds = [1, 2, 3]", files="small.wcnf")
        buffer = io.StringIO()
        with contextlib.redirect_stdout(buffer):
            run.main([str(grid), "--dry-run"])
        lines = buffer.getvalue().splitlines()
        self.assertEqual(lines[-1], "4 runs")
        self.assertEqual(sum("--ls-seed=" in line for line in lines), 3)

    def test_solved_in_keeps_the_solved_instances(self):
        earlier = self.dir / "earlier.csv"
        earlier.write_text(f"instance,status\n{self.dir}/small.wcnf,OPTIMUM FOUND\n"
                           f"{self.dir}/four.wcnf,TIMEOUT\n")
        buffer = io.StringIO()
        with contextlib.redirect_stdout(buffer):
            run.main([str(self.grid('plain = ""\n')), "--dry-run", "--solved-in", str(earlier)])
        lines = buffer.getvalue().splitlines()
        self.assertEqual(lines[-1], "1 runs")
        self.assertIn("small.wcnf", lines[0])


if __name__ == "__main__":
    unittest.main()
