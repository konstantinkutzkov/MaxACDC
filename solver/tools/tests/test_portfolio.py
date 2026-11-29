import gzip
import io
import json
import lzma
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
import portfolio
sys.path.insert(0, str(TOOLS / "analysis"))
import warm_selector


class PortfolioTests(unittest.TestCase):
    def test_original_hard_clause_classification(self):
        cases = [
            (b"1 1 0 1 -1 0\n", False),
            (b"1 1 0 c inline comment\nh 2 0\n", True),
            (b"1 1\n-2 0 h\n3 0\n", True),
            (b"p cnf 4 3\n1 0 -1 0 0\n", False),
            (b"p wcnf 3 2\n1 0 1 3 0\n", False),
            (b"p wcnf 3 2 9\n1 2 0 1 -2 0\n", False),
            (b"p wcnf 3 2 9\n1 2 0 10 -2 0\n", True),
            (b"h 1 -1 0\n1 1 0\n", True),
        ]
        for raw, expected in cases:
            with self.subTest(raw=raw):
                self.assertEqual(portfolio.has_hard_clauses(io.BytesIO(raw)), expected)

    def test_reject_weighted_input_after_hard_record(self):
        for raw in (b"h 1 0 2 -1 0\n", b"p wcnf 1 2 10\n10 1 0\n2 -1 0\n"):
            with self.assertRaisesRegex(ValueError, "unit-weight"):
                portfolio.has_hard_clauses(io.BytesIO(raw))

    def test_dispatch_paths_preserve_data_and_native_exit(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            binary = folder / "fake_solver"
            binary.write_text(
                "#!/usr/bin/env python3\n"
                "import json,pathlib,sys\n"
                "p=pathlib.Path(sys.argv[-1])\n"
                "print(json.dumps([sys.argv[1:-1],p.read_text(),str(p)]))\n"
                "sys.exit(30)\n"
            )
            binary.chmod(0o755)
            soft = b"c metadata mentions h\np cnf 3 1\n1 -2 0\n"
            mixed = b"1 1 0 h -1 0\n"
            cases = [
                (soft, None, (), "all-soft"),
                (soft, gzip.compress, ("--mixed-action", "activate"), "all-soft"),
                (mixed, lzma.compress, (), "stay"),
                (mixed, gzip.compress, ("--mixed-action", "activate", "--warm-conflicts", "15"), "activate"),
                (mixed, None, ("--mixed-action", "plain"), "plain"),
            ]
            for raw, compress, flags, expected in cases:
                packed = compress(raw) if compress else raw
                for use_stdin in (True, False):
                    with self.subTest(route=expected, compress=compress, stdin=use_stdin):
                        path = folder / "fixture"
                        path.write_bytes(packed)
                        arg = "-" if use_stdin else str(path)
                        run = subprocess.run(
                            [sys.executable, str(TOOLS / "portfolio.py"), "--binary", str(binary), *flags, arg],
                            input=packed if use_stdin else None, capture_output=True, timeout=10,
                        )
                        self.assertEqual(run.returncode, 30, run.stderr)
                        status, invocation = run.stdout.decode().splitlines()
                        self.assertIn("route=" + expected, status)
                        native, original, solver_file = json.loads(invocation)
                        self.assertEqual(original.encode(), raw)
                        if use_stdin or compress:
                            self.assertFalse(Path(solver_file).exists())
                        else:
                            self.assertEqual(Path(solver_file), path.resolve())
                        if expected == "all-soft":
                            self.assertEqual(native, list(portfolio.ENCODER_FLAGS))
                        elif expected == "plain":
                            self.assertEqual(native, ["-no-acdc-low-degree"])
                        else:
                            self.assertIn("-no-acdc-low-degree", native)
                            self.assertIn("-acdc-warm=" + ("1" if expected == "stay" else "2"), native)
                            self.assertIn("-acdc-warm-conflicts=" + ("0" if expected == "stay" else "15"), native)

    def test_wall_limit_kills_the_native_process(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "slow_solver"
            binary.write_text("#!/usr/bin/env python3\nimport time\ntime.sleep(30)\n")
            binary.chmod(0o755)
            run = subprocess.run(
                [sys.executable, str(TOOLS / "portfolio.py"), "--binary", str(binary), "--time-limit", "1"],
                input=b"1 1 0\n", capture_output=True, timeout=5,
            )
            self.assertEqual(run.returncode, 124)
            self.assertIn(b"wall time limit reached", run.stdout)

    def test_model_protocol_uses_live_features_and_preserves_native_output(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            model = folder / "model.json"
            tree = {"counter": "open_unit_fraction", "le": 0.1,
                    "left": {"action": "stay"}, "right": {"action": "activate"}}
            model.write_text(json.dumps({"tree": tree}))
            event = {k: 0 for k in (*warm_selector.COUNTERS, *warm_selector.OPEN)}
            event.update(candidates=10, open_unit=4, open_checked=8, input_vars=2,
                         input_hard_widths=[0] * 11, input_soft_widths=[0] * 11)
            native = folder / "fake_solver"
            cp_file = folder / "checkpoint"
            native.write_text(
                "#!/usr/bin/env python3\nimport pathlib,sys\n"
                "if '-acdc-warm=3' in sys.argv:\n"
                " assert pathlib.Path(sys.argv[-1]).read_bytes().startswith(b'h')\n"
                " print('c acdc-warm-checkpoint ' + pathlib.Path(__file__).with_name('checkpoint').read_text(), flush=True)\n"
                " print('reply=' + sys.stdin.readline().strip(), flush=True)\n"
                " assert sys.stdin.read() == ''\n"
                "sys.stdout.buffer.write(bytes([255,10]))\nsys.exit(30)\n")
            native.chmod(0o755)
            args = [sys.executable, str(TOOLS / "portfolio.py"), "--model", str(model), "--binary", str(native)]
            for payload, expected in [(event, "activate"), (dict(event, open_checked=0, open_unit=0), "stay"),
                                      (dict(event, candidates=0), "stay"), ({"incumbent": 1}, "stay")]:
                cp_file.write_text(json.dumps(payload))
                run = subprocess.run(args, input=gzip.compress(b"h 1 0\n1 -1 0\n"), capture_output=True, timeout=5)
                self.assertEqual(run.returncode, 30, run.stderr)
                self.assertIn(b"route=model", run.stdout)
                self.assertIn(b"reply=" + expected.encode() + b"\n", run.stdout)
                self.assertTrue(run.stdout.endswith(bytes([255, 10])))
            soft = subprocess.run(args, input=b"1 -1 0\n", capture_output=True, timeout=5)
            self.assertEqual(soft.returncode, 30)
            self.assertIn(b"route=all-soft", soft.stdout)
            self.assertNotIn(b"reply=", soft.stdout)
            both = subprocess.run([*args, "--mixed-action", "activate"], capture_output=True, timeout=5)
            self.assertEqual(both.returncode, 2)
            self.assertIn(b"not allowed", both.stderr)
            # Model validation precedes input handling and solver startup.
            bad = dict(tree, counter="activation_seconds")
            model.write_text(json.dumps(bad))
            rejected = subprocess.run([*args, str(folder / "missing")], capture_output=True)
            self.assertEqual(rejected.returncode, 2)
            self.assertIn(b"invalid model", rejected.stderr)
            self.assertNotIn(b"portfolio route=", rejected.stdout)
            for invalid in (dict(tree, le=float("inf")), dict(tree, le=False), {"action": "wait"},
                            dict(tree, left=dict(tree, left=tree))):
                model.write_text(json.dumps(invalid))
                with self.assertRaises(ValueError):
                    warm_selector.read_model(model)

    def test_model_deadline_reaps_child_that_never_reaches_checkpoint(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "slow_solver"
            binary.write_text("#!/usr/bin/env python3\nimport sys\nsys.stdin.readline()\n")
            binary.chmod(0o755)
            model = TOOLS.parent / "results/warm_selector_45s_model.json"
            run = subprocess.run([sys.executable, str(TOOLS / "portfolio.py"), "--time-limit", "1",
                                  "--model", str(model), "--binary", str(binary)],
                                 input=b"h 1 0\n", capture_output=True, timeout=5)
            self.assertEqual(run.returncode, 124, run.stderr)
            self.assertIn(b"wall time limit reached", run.stdout)


if __name__ == "__main__":
    unittest.main()
