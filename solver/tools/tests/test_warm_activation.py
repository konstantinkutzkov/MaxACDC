"""Check native mixed-formula continuations against exhaustive MaxSAT.

Reproduce solver/results/warm_exactness.csv from the repository root with the two
builds in solver/maxacdc/code/simp. Run solver/tools/analysis/warm_exactness.py
using --binary for each of maxacdc_release and maxacdc. Each binary hash has one
row for --seed-start 0 --count 30 --conflicts 0 and one for --seed-start 30
--count 150 --conflicts 1. Run both via Python 3 and concatenate with one header.
"""

import os
from pathlib import Path
import selectors
import subprocess
import sys
import tempfile
import unittest

SOLVER = Path(__file__).resolve().parents[2]
FIXTURES = SOLVER / "tests" / "data"
BINARIES = [SOLVER / "maxacdc" / "code" / "simp" / exe for exe in ("maxacdc_release", "maxacdc")]
sys.path.insert(0, str(SOLVER / "tools"))

from analysis import warm_exactness as warm


def model_flags(conflicts):
    _, flags = warm.portfolio.route(True, "model", conflicts)
    return [*flags, "-acdc-warm-fingerprint"]


def deterministic_records(output, name):
    return [{k: v for k, v in record.items() if k not in warm.TIMING} for record in warm.records(output, name)]


def send_after_checkpoint(binary, path, command):
    """Keep stdin open and idle until the full checkpoint has arrived on stdout."""
    with subprocess.Popen([str(binary), *model_flags(0), str(path)], stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE) as process:
        prefix = bytearray()
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(process.stdout, selectors.EVENT_READ)
                while not any(line.startswith(b"c acdc-warm-checkpoint ") for line in prefix.split(b"\n")[:-1]):
                    if not selector.select(5):
                        raise AssertionError("solver did not flush the checkpoint before requesting its command")
                    chunk = os.read(process.stdout.fileno(), 8192)
                    if not chunk:
                        raise AssertionError(f"solver exited before its checkpoint: {prefix.decode()}")
                    prefix.extend(chunk)
            tail, errors = process.communicate(command.encode(), timeout=5)
            return process.returncode, prefix.decode() + tail.decode(), errors.decode()
        finally:
            if process.poll() is None:
                process.kill()


@unittest.skipUnless(any(binary.exists() for binary in BINARIES), "build MaxACDC to check warm activation")
class WarmActivationTest(unittest.TestCase):
    def test_common_checkpoint_before_an_improvement(self):
        for binary in filter(Path.is_file, BINARIES):
            with self.subTest(binary=binary.name):
                checkpoint, attachment, optimum = warm.compare(binary, FIXTURES / "warm_activation_mixed.wcnf")
                self.assertLess(optimum["cost"], checkpoint["incumbent"])
                self.assertGreater(checkpoint["open_samples"], 0)
                self.assertGreater(checkpoint["open_reads"], 0)
                self.assertGreaterEqual(checkpoint["open_nodes"], checkpoint["open_samples"])
                for field in ("clauses", "units", "remapped", "eliminated", "aux_skipped"):
                    self.assertGreater(attachment[field], 0, field)

    def test_root_conflict_proves_the_incumbent(self):
        for binary in filter(Path.is_file, BINARIES):
            with self.subTest(binary=binary.name):
                checkpoint, attachment, optimum = warm.compare(binary, FIXTURES / "warm_activation_conflict.wcnf")
                self.assertEqual(attachment["conflict"], 1)
                self.assertEqual(checkpoint["incumbent"], optimum["cost"])

    def test_new_auxiliary_survives_improving_the_incumbent(self):
        for binary in filter(Path.is_file, BINARIES):
            with self.subTest(binary=binary.name):
                checkpoint, attachment, optimum = warm.compare(binary, FIXTURES / "warm_activation_aux.wcnf")
                self.assertGreater(attachment["aux"], 0)
                self.assertGreater(attachment["clauses"], 0)
                self.assertLess(optimum["cost"], checkpoint["incumbent"])

    def test_shadow_observer_detects_broken_clause_at_an_open_node(self):
        instance = warm.generate("short", 12)
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "input.wcnf"
            with path.open("w") as output:
                warm.wcnf.write_wcnf(instance, output)
            for binary in filter(Path.is_file, BINARIES):
                with self.subTest(binary=binary.name):
                    flags = warm.portfolio.route(True, "stay", 0)[1]
                    output = warm.solve(binary, path, flags, instance, warm.brute.solve(instance))
                    checkpoint, = warm.records(output, "acdc-warm-checkpoint")
                    self.assertIsNone(checkpoint["fingerprint"])
                    self.assertGreater(checkpoint["open_broken"], 0)
                    self.assertGreaterEqual(checkpoint["open_checked"], checkpoint["open_broken"])
                    self.assertFalse(warm.records(output, "acdc-activation"))

    def test_search_finishes_before_the_threshold(self):
        for binary in filter(Path.is_file, BINARIES):
            with self.subTest(binary=binary.name):
                path = FIXTURES / "warm_activation_mixed.wcnf"
                original = warm.wcnf.read(str(path))
                flags = warm.portfolio.route(True, "activate", 1000000)[1]
                output = warm.solve(binary, path, flags, original, warm.brute.solve(original))
                self.assertFalse(warm.records(output, "acdc-warm-checkpoint"))
                self.assertFalse(warm.records(output, "acdc-activation"))
                end, = warm.records(output, "acdc-warm-end")
                self.assertFalse(end["checkpoint"])
                self.assertEqual(end["reason"], "finished")

    def test_model_commands_continue_the_same_live_state(self):
        path = FIXTURES / "warm_activation_mixed.wcnf"
        original = warm.wcnf.read(str(path))
        optimum = warm.brute.solve(original)
        commands = [("stay\n", "stay", "controller"), ("activate\n", "activate", "controller"),
                    ("typo\n", "stay", "fallback"), ("", "stay", "fallback"), ("activate", "stay", "fallback")]
        for binary in filter(Path.is_file, BINARIES):
            forced = {}
            for action in ("stay", "activate"):
                _, flags = warm.portfolio.route(True, action, 0)
                forced[action] = warm.solve(binary, path, [*flags, "-acdc-warm-fingerprint"], original, optimum)
            for command, action, source in commands:
                with self.subTest(binary=binary.name, command=command):
                    rc, output, errors = send_after_checkpoint(binary, path, command)
                    self.assertEqual(rc, 30, errors + output)
                    self.assertEqual(warm.check.check_output(original, output, optimum), [], output)
                    self.assertIn("s OPTIMUM FOUND", output.splitlines())
                    self.assertEqual(warm.records(output, "acdc-warm-action"), [dict(action=action, source=source)])
                    self.assertEqual(warm.work(output), warm.work(forced[action]))
                    self.assertEqual(warm.costs(output), warm.costs(forced[action]))
                    for name in ("acdc-warm-checkpoint", "acdc-activation"):
                        self.assertEqual(deterministic_records(output, name), deterministic_records(forced[action], name))
                    checkpoint, = warm.records(output, "acdc-warm-checkpoint")
                    self.assertTrue(checkpoint["fingerprint"])
                    if action == "activate":
                        attachment, = warm.records(output, "acdc-activation")
                        self.assertGreater(attachment["clauses"], 0)
                        self.assertGreater(attachment["units"], 0)
                        self.assertLess(optimum["cost"], checkpoint["incumbent"])
                    else:
                        self.assertFalse(warm.records(output, "acdc-activation"))

    def test_model_mode_finishes_with_stdin_open_before_checkpoint(self):
        path = FIXTURES / "warm_activation_mixed.wcnf"
        original = warm.wcnf.read(str(path))
        for binary in filter(Path.is_file, BINARIES):
            with self.subTest(binary=binary.name):
                reader, writer = os.pipe()
                with os.fdopen(reader, "rb") as idle, os.fdopen(writer, "wb"):
                    run = subprocess.run([str(binary), *model_flags(1000000), str(path)], stdin=idle,
                                         capture_output=True, text=True, timeout=5)
                self.assertEqual(run.returncode, 30, run.stderr + run.stdout)
                self.assertEqual(warm.check.check_output(original, run.stdout, warm.brute.solve(original)), [])
                self.assertIn("s OPTIMUM FOUND", run.stdout.splitlines())
                for name in ("acdc-warm-checkpoint", "acdc-warm-action", "acdc-activation"):
                    self.assertFalse(warm.records(run.stdout, name))
                end, = warm.records(run.stdout, "acdc-warm-end")
                self.assertFalse(end["checkpoint"])
                self.assertEqual(end["reason"], "finished")

if __name__ == "__main__":
    unittest.main()
