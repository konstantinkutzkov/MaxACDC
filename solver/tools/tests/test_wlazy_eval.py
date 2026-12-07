"""Tests for WMaxACDC's weighted lazy constraint evaluator (-acdc-lazy)."""

import json
from pathlib import Path
import random
import re
import subprocess
import sys
import tempfile
import unittest

SOLVER = Path(__file__).resolve().parents[2]
FIXTURES = SOLVER / "tests" / "data"
BINARIES = [SOLVER / "wmaxacdc" / "code" / "simp" / exe for exe in ("wmaxacdc_release", "wmaxacdc")]
sys.path.insert(0, str(SOLVER / "tools"))

import brute
import check
import wcnf


def run_solver(binary, path, flags):
    return subprocess.run(
        [str(binary), *flags, str(path)],
        capture_output=True,
        text=True,
        timeout=30,
    )


def parse_json_line(output, prefix):
    for line in output.splitlines():
        if line.startswith(prefix):
            return json.loads(line[len(prefix):])
    return None


def random_weighted_instance(seed, n_vars=13, n_hard=8, n_soft=46, huge=False, bmo=False):
    rng = random.Random(seed)
    hard = []
    soft = []
    for _ in range(n_hard):
        k = rng.choice([2, 2, 3, 4])
        vs = rng.sample(range(1, n_vars + 1), k)
        hard.append(tuple(v if rng.random() < 0.5 else -v for v in vs))
    layers = [1, 10**4, 10**8, 10**12]
    for _ in range(n_soft):
        k = rng.choice([1, 2, 2, 3, 4])
        vs = rng.sample(range(1, n_vars + 1), k)
        if bmo:
            w = rng.choice(layers)
        elif huge:
            w = rng.randint(10**11, 10**15)
        else:
            w = int(10 ** rng.uniform(0, 5))
        soft.append((max(1, w), tuple(v if rng.random() < 0.5 else -v for v in vs)))
    return wcnf.Instance(num_vars=n_vars, hard=hard, soft=soft)


@unittest.skipUnless(any(binary.exists() for binary in BINARIES), "build WMaxACDC to test -acdc-lazy")
class WeightedLazyEvaluatorTest(unittest.TestCase):
    def test_cli_refusals(self):
        binary = next(b for b in BINARIES if b.is_file())
        fixture = FIXTURES / "c53_all_soft_violated.wcnf"
        bad_flag_sets = [
            ["-acdc-encode", "-acdc-lazy"],
            ["-acdc-lazy-pre-lk"],
            ["-no-acdc-lazy-pre-lk"],
            ["-acdc-lazy-lk"],
            ["-no-acdc-lazy-lk"],
            ["-acdc-lazy-lk-prop"],
            ["-acdc-lazy-pre-prop"],
            ["-no-acdc-lazy-pre-prop"],
            ["-acdc-lazy-bin"],
            ["-acdc-encode", "-acdc-lazy-lk"],
            ["-acdc-encode", "-no-acdc-lazy-lk"],
            ["-acdc-encode", "-acdc-lazy-lk-prop"],
            ["-acdc-encode", "-acdc-lazy-pre-prop"],
            ["-acdc-encode", "-no-acdc-lazy-pre-prop"],
            ["-acdc-encode", "-acdc-lazy-bin"],
            ["-acdc-lazy-promote=0"],
            ["-acdc-lazy-promote=1"],
            ["-acdc-lazy-promote-cap=32"],
            ["-acdc-encode", "-acdc-lazy-promote=1"],
            ["-acdc-lazy", "-acdc-encode-dump"],
            ["-acdc-lazy", "-acdc-dedup"],
            ["-acdc-lazy", "-acdc-max-terms=8"],
            ["-acdc-lazy", "-acdc-budget=1"],
            ["-acdc-lazy", "-acdc-nonstrict", "-acdc-nonstrict-budget=1"],
            ["-acdc-lazy", "-acdc-esc-ticks=100"],
            ["-acdc-esc-ticks=100"],
            ["-acdc-lazy", "-acdc-lazy-promote-cap=16"],
            ["-acdc-lazy-lift"],
            ["-no-acdc-lazy-lift"],
            ["-acdc-lazy-swap"],
            ["-no-acdc-lazy-swap"],
            ["-acdc-encode", "-acdc-lazy-lift"],
            ["-acdc-encode", "-acdc-lazy-swap"],
        ]
        for flags in bad_flag_sets:
            with self.subTest(flags=flags):
                res = run_solver(binary, fixture, flags)
                self.assertEqual(res.returncode, 1, res.stdout + res.stderr)

    def test_default_lazy_is_h3a_pre(self):
        binary = next(b for b in BINARIES if b.is_file())
        fixture = FIXTURES / "c53_all_soft_violated.wcnf"
        res = run_solver(binary, fixture, ["-no-acdc-low-degree", "-acdc-lazy"])
        self.assertEqual(res.returncode, 30, res.stdout + res.stderr)
        stats = parse_json_line(res.stdout, "c acdc-lazy ")
        self.assertIsNotNone(stats, res.stdout)
        self.assertEqual(stats["pre_lk"], 1)
        self.assertEqual(stats["lk"], 1)
        self.assertEqual(stats["pre_prop"], 1)
        self.assertEqual(stats["lk_prop"], 0)
        self.assertEqual(stats["bin"], 0)
        self.assertEqual(stats["promote_k"], 0)

        res_off = run_solver(
            binary,
            fixture,
            [
                "-no-acdc-low-degree",
                "-acdc-lazy",
                "-no-acdc-lazy-pre-lk",
                "-no-acdc-lazy-lk",
                "-no-acdc-lazy-pre-prop",
            ],
        )
        self.assertEqual(res_off.returncode, 30, res_off.stdout + res_off.stderr)
        stats_off = parse_json_line(res_off.stdout, "c acdc-lazy ")
        self.assertIsNotNone(stats_off, res_off.stdout)
        self.assertEqual(stats_off["pre_lk"], 0)
        self.assertEqual(stats_off["lk"], 0)
        self.assertEqual(stats_off["pre_prop"], 0)
        self.assertEqual(stats_off["promote_k"], 0)

    def test_fixtures_exactness(self):
        unsat_path = FIXTURES / "c53_encoder_hard_unsat.wcnf"
        unsat_inst = wcnf.read(str(unsat_path))
        unsat_opt = brute.solve(unsat_inst)
        all_soft = FIXTURES / "c53_all_soft_violated.wcnf"
        all_soft_inst = wcnf.read(str(all_soft))
        all_soft_opt = brute.solve(all_soft_inst)

        for binary in filter(Path.is_file, BINARIES):
            for mode in (
                ["-no-acdc-low-degree", "-acdc-lazy", "-acdc-lazy-promote=0"],
                ["-no-acdc-low-degree", "-acdc-lazy", "-acdc-nonstrict"],
                ["-acdc-lazy", "-acdc-nonstrict", "-acdc-lazy-promote=1", "-acdc-lazy-promote-cap=16"],
            ):
                with self.subTest(binary=binary.name, mode=mode):
                    r_unsat = run_solver(binary, unsat_path, mode)
                    self.assertEqual(r_unsat.returncode, 20, r_unsat.stdout + r_unsat.stderr)
                    self.assertEqual(check.check_output(unsat_inst, r_unsat.stdout, unsat_opt), [])

                    r_sat = run_solver(binary, all_soft, mode)
                    self.assertEqual(r_sat.returncode, 30, r_sat.stdout + r_sat.stderr)
                    self.assertEqual(check.check_output(all_soft_inst, r_sat.stdout, all_soft_opt), [])

    def test_weighted_huge64_bmo_and_promotion(self):
        binary = next(b for b in BINARIES if b.is_file())
        total_conflicts = 0
        total_promoted = 0
        total_recovers = 0
        with tempfile.TemporaryDirectory() as td:
            cases = [
                (101, False, False),
                (102, False, False),
                (103, True, False),   # 64-bit weights up to 10^15
                (104, True, False),
                (105, False, True),   # multi-layer BMO
                (106, False, True),
            ]
            for seed, huge, bmo in cases:
                inst = random_weighted_instance(seed, n_vars=13, n_hard=8, n_soft=48, huge=huge, bmo=bmo)
                expected = brute.solve(inst)
                path = Path(td) / f"w_{seed}.wcnf"
                with path.open("w") as f:
                    wcnf.write_wcnf(inst, f)
                for flags in (
                    ["-no-acdc-low-degree", "-acdc-lazy", "-acdc-nonstrict"],
                    ["-no-acdc-low-degree", "-acdc-lazy", "-no-acdc-lazy-pre-lk", "-no-acdc-lazy-lk", "-no-acdc-lazy-pre-prop", "-acdc-nonstrict"],
                    ["-no-acdc-low-degree", "-acdc-lazy", "-no-acdc-lazy-lk", "-no-acdc-lazy-pre-prop", "-acdc-nonstrict"],
                    ["-no-acdc-low-degree", "-acdc-lazy", "-no-acdc-lazy-pre-prop", "-acdc-nonstrict"],
                    ["-no-acdc-low-degree", "-acdc-lazy", "-acdc-lazy-lk-prop", "-no-acdc-lazy-pre-prop", "-acdc-nonstrict"],
                    ["-no-acdc-low-degree", "-acdc-lazy", "-acdc-lazy-lk-prop", "-acdc-nonstrict", "-acdc-lazy-promote=1", "-acdc-lazy-promote-cap=16"],
                    ["-no-acdc-low-degree", "-acdc-lazy", "-acdc-lazy-bin", "-no-acdc-lazy-pre-prop", "-acdc-nonstrict"],
                    ["-no-acdc-low-degree", "-acdc-lazy", "-acdc-lazy-bin", "-acdc-nonstrict", "-acdc-lazy-promote=1", "-acdc-lazy-promote-cap=16"],
                    ["-acdc-lazy", "-acdc-max-delay=5", "-acdc-gate-hard-only", "-acdc-nonstrict"],
                ):
                    with self.subTest(seed=seed, huge=huge, bmo=bmo, flags=flags):
                        res = run_solver(binary, path, flags)
                        want_rc = 20 if expected["status"] == "UNSATISFIABLE" else 30
                        self.assertEqual(res.returncode, want_rc, res.stdout + res.stderr)
                        self.assertEqual(check.check_output(inst, res.stdout, expected), [])
                        stats = parse_json_line(res.stdout, "c acdc-lazy ")
                        if stats is not None:
                            total_conflicts += stats["conflicts"]
                            total_promoted += stats["promoted"]
                            total_recovers += stats["recovers"]
        self.assertGreater(total_recovers, 0)

    def test_lk_cache_and_order_identity(self):
        """Phase 4: -acdc-lk-cache matches -acdc-lk-order bit-for-bit on conflicts & decisions."""
        def parse_stat(output, key):
            m = re.search(rf"c {key}\s*:\s*(\d+)", output)
            return int(m.group(1)) if m else None

        with tempfile.TemporaryDirectory() as td:
            cases = [
                (201, False, False),
                (202, False, False),
                (203, True, False),   # 64-bit weights
                (204, False, True),   # multi-layer BMO
            ]
            for seed, huge, bmo in cases:
                inst = random_weighted_instance(seed, n_vars=14, n_hard=8, n_soft=56, huge=huge, bmo=bmo)
                expected = brute.solve(inst)
                want_rc = 20 if expected["status"] == "UNSATISFIABLE" else 30
                path = Path(td) / f"lkc_{seed}.wcnf"
                with path.open("w") as f:
                    wcnf.write_wcnf(inst, f)
                for binary in filter(Path.is_file, BINARIES):
                    for base_flags in (
                        ["-no-acdc-low-degree"],
                        ["-no-acdc-low-degree", "-acdc-lazy", "-acdc-nonstrict"],
                        ["-no-acdc-low-degree", "-acdc-encode", "-acdc-nonstrict"],
                    ):
                        with self.subTest(binary=binary.name, case=seed, base=base_flags):
                            r_heap = run_solver(binary, path, base_flags + ["-acdc-lk-order"])
                            r_cache = run_solver(binary, path, base_flags + ["-acdc-lk-cache"])
                            self.assertEqual(r_heap.returncode, want_rc, r_heap.stdout + r_heap.stderr)
                            self.assertEqual(r_cache.returncode, want_rc, r_cache.stdout + r_cache.stderr)
                            self.assertEqual(check.check_output(inst, r_heap.stdout, expected), [])
                            self.assertEqual(check.check_output(inst, r_cache.stdout, expected), [])
                            self.assertEqual(parse_stat(r_heap.stdout, "conflicts"), parse_stat(r_cache.stdout, "conflicts"))
                            self.assertEqual(parse_stat(r_heap.stdout, "decisions"), parse_stat(r_cache.stdout, "decisions"))


    def test_corollary3_lifting(self):
        """Corollary 3 (-acdc-lazy-lift, default on): Tseit2, Pure1H, PureKH, traps, and -no-acdc-lazy-lift."""
        # Primary vars 1..4; 5: Tseit2 OR-soft; 6: Tseit2 AND-soft; 7,8: mixed-sign Pure1H;
        # 9: PureKH conjunction; 10,11: shared Set Cover pair (rejected); 12,13: overlapping k=2 gates (only 1 lifted).
        hard = [
            [-5, 1, 2], [5, -1], [5, -2],             # 5 <-> (1 v 2), soft (5, +5)
            [-6, 2, 3], [6, -2], [6, -3],             # 6 <-> (2 v 3), soft (4, -6) => (-2 ^ -3)
            [7, 1, -4],                                # Pure1H: soft (3, -7) => (1 v -4)
            [8, -1, 4],                                # Pure1H: soft (2, -8) => (-1 v 4)
            [9, 3], [9, -4],                           # PureKH: soft (6, -9) => (3 ^ -4)
            [10, 11, 2],                               # Set Cover pair (10,11 share clause -> not lifted)
            [-12, 13, 4], [12, -13], [12, -4], [-13, -4],  # mutual k=2 gate trap
        ]
        soft = [
            (5, [5]), (4, [-6]), (3, [-7]), (2, [-8]), (6, [-9]),
            (3, [-10]), (4, [-11]), (2, [12]), (2, [-13]),
        ]
        inst = wcnf.Instance(13, hard, soft)
        expected = brute.solve(inst)
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "c3_lift.wcnf"
            with path.open("w") as f:
                wcnf.write_wcnf(inst, f)
            for binary in filter(Path.is_file, BINARIES):
                with self.subTest(binary=binary.name):
                    base = ["-no-acdc-low-degree", "-no-pre", "-acdc-lazy", "-acdc-nonstrict"]
                    r_on = run_solver(binary, path, base)
                    r_off = run_solver(binary, path, base + ["-no-acdc-lazy-lift"])
                    self.assertEqual(r_on.returncode, 30, r_on.stdout + r_on.stderr)
                    self.assertEqual(r_off.returncode, 30, r_off.stdout + r_off.stderr)
                    self.assertEqual(check.check_output(inst, r_on.stdout, expected), [])
                    self.assertEqual(check.check_output(inst, r_off.stdout, expected), [])
                    s_on = parse_json_line(r_on.stdout, "c acdc-lazy ")
                    s_off = parse_json_line(r_off.stdout, "c acdc-lazy ")
                    self.assertGreaterEqual(s_on["lift_tseit"], 2)
                    self.assertEqual(s_on["lift_1h"], 2)
                    self.assertEqual(s_on["lift_kh"], 1)
                    self.assertEqual((s_off["lift_tseit"], s_off["lift_1h"], s_off["lift_kh"]), (0, 0, 0))

    def test_corollary4_pair_swap(self):
        """Corollary 4 (-acdc-lazy-swap, default on): EO root units, lazy swaps, virtual conj/disj, traps, and Cor 3+4."""
        # 1..3: 3-way EO group (3->1 yields root unit ~3; 2->1 yields lazy swap with sibling escape stripped);
        # 6: Tseit2 gate 6 <-> (4 v 5) (Corollary 3 + Corollary 4 ordRank interaction);
        # 7: binary implication (-4 v 7) + long softs on dst=1 and ~dst=-1 (virtual conj/disj);
        # 9..11: impossible-swap traps (empty R_h and allForcedFalse).
        hard = [
            [-1, -2], [-1, -3], [-2, -3], [1, 2, 3],
            [2, 4, 5],
            [-6, 4, 5], [6, -4], [6, -5],
            [-4, 7], [-5, 8], [-8, -7],
            [-9, -10], [9, -10], [-9, -11], [-10, 11],
        ]
        soft = [
            (6, [1]), (3, [2]), (1, [3]),
            (4, [6]), (2, [-7]), (2, [8]),
            (3, [1, 7, -8]), (2, [-1, 7, 8]),
            (3, [9]), (2, [10]), (1, [11]),
        ]
        inst = wcnf.Instance(11, hard, soft)
        expected = brute.solve(inst)
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "c4_swap.wcnf"
            with path.open("w") as f:
                wcnf.write_wcnf(inst, f)
            for binary in filter(Path.is_file, BINARIES):
                with self.subTest(binary=binary.name):
                    base = ["-no-acdc-low-degree", "-no-pre", "-acdc-lazy", "-acdc-nonstrict"]
                    r_on = run_solver(binary, path, base)
                    r_off = run_solver(binary, path, base + ["-no-acdc-lazy-swap"])
                    self.assertEqual(r_on.returncode, 30, r_on.stdout + r_on.stderr)
                    self.assertEqual(r_off.returncode, 30, r_off.stdout + r_off.stderr)
                    self.assertEqual(check.check_output(inst, r_on.stdout, expected), [])
                    self.assertEqual(check.check_output(inst, r_off.stdout, expected), [])
                    s_on = parse_json_line(r_on.stdout, "c acdc-lazy ")
                    s_off = parse_json_line(r_off.stdout, "c acdc-lazy ")
                    self.assertGreaterEqual(s_on["swap_units"], 1)
                    self.assertGreaterEqual(s_on["swap_cons"], 1)
                    self.assertGreaterEqual(s_on["lift_tseit"], 1)
                    self.assertEqual((s_off["swap_units"], s_off["swap_cons"]), (0, 0))

    def test_min_soft_pct_gate(self):
        """-acdc-min-soft-pct (default 1.0): plain fallback below threshold, BMO safety, boundary, and CLI checks."""
        def parse_stat(output, key):
            m = re.findall(rf"c {key}\s*:\s*(\d+)", output)
            return int(m[-1]) if m else None

        # Non-BMO sparse-soft instance: V=120, S=1 (0.8333% < 1.0%)
        hard_sparse = [[i, i + 1] for i in range(1, 120)] + [[-1, -2], [-2, -3], [1, 3]]
        soft_sparse = [(5, [1])]
        inst_sparse = wcnf.Instance(120, hard_sparse, soft_sparse)

        # Exact boundary instance: V=200, S=2 (1.0000%)
        hard_boundary = [[i, i + 1] for i in range(1, 200)] + [[-1, -2]]
        soft_boundary = [(5, [1]), (3, [2])]
        inst_boundary = wcnf.Instance(200, hard_boundary, soft_boundary)

        # BMO instance below 1%: V=250, S=2 (0.8000% < 1.0%), weights 100 > 1
        hard_bmo = [[i, i + 1] for i in range(1, 250)] + [[-1, -2], [1, 2, 3], [-2, -3]]
        soft_bmo = [(100, [1]), (1, [2])]
        inst_bmo = wcnf.Instance(250, hard_bmo, soft_bmo)

        with tempfile.TemporaryDirectory() as td:
            p_sparse = Path(td) / "sparse.wcnf"
            p_boundary = Path(td) / "boundary.wcnf"
            p_bmo = Path(td) / "bmo.wcnf"
            for p, inst in ((p_sparse, inst_sparse), (p_boundary, inst_boundary), (p_bmo, inst_bmo)):
                with p.open("w") as f:
                    wcnf.write_wcnf(inst, f)

            for binary in filter(Path.is_file, BINARIES):
                with self.subTest(binary=binary.name):
                    # 1. Default 1.0% gates sparse instance (0.8333%) -> bit-for-bit plain
                    r_plain = run_solver(binary, p_sparse, ["-no-acdc-low-degree"])
                    r_gated = run_solver(binary, p_sparse, ["-no-acdc-low-degree", "-acdc-lazy", "-acdc-lk-cache"])
                    r_override = run_solver(binary, p_sparse, ["-no-acdc-low-degree", "-acdc-lazy", "-acdc-lk-cache", "-acdc-min-soft-pct=0"])
                    self.assertEqual(r_plain.returncode, 30, r_plain.stdout + r_plain.stderr)
                    self.assertEqual(r_gated.returncode, 30, r_gated.stdout + r_gated.stderr)
                    self.assertEqual(r_override.returncode, 30, r_override.stdout + r_override.stderr)
                    self.assertNotIn("c acdc-min-soft-pct:", r_plain.stdout)
                    self.assertIn("c acdc-min-soft-pct:", r_gated.stdout)
                    self.assertNotIn("c acdc-lazy ", r_gated.stdout)
                    self.assertNotIn("c acdc-min-soft-pct:", r_override.stdout)
                    self.assertIn("c acdc-lazy ", r_override.stdout)
                    for stat in ("conflicts", "decisions", "propagations"):
                        self.assertEqual(parse_stat(r_gated.stdout, stat), parse_stat(r_plain.stdout, stat))

                    # 2. Exact boundary 1.0000%: active at default 1.0%, gated at 1.01%
                    r_b_on = run_solver(binary, p_boundary, ["-no-acdc-low-degree", "-acdc-lazy"])
                    r_b_off = run_solver(binary, p_boundary, ["-no-acdc-low-degree", "-acdc-lazy", "-acdc-min-soft-pct=1.01"])
                    self.assertEqual(r_b_on.returncode, 30, r_b_on.stdout + r_b_on.stderr)
                    self.assertEqual(r_b_off.returncode, 30, r_b_off.stdout + r_b_off.stderr)
                    self.assertIn("c acdc-lazy ", r_b_on.stdout)
                    self.assertNotIn("c acdc-min-soft-pct:", r_b_on.stdout)
                    self.assertIn("c acdc-min-soft-pct:", r_b_off.stdout)
                    self.assertNotIn("c acdc-lazy ", r_b_off.stdout)

                    # 3. BMO instance below 1%: kEnc cleared before BMO hardening layers
                    r_bmo_plain = run_solver(binary, p_bmo, ["-no-acdc-low-degree"])
                    r_bmo_gated = run_solver(binary, p_bmo, ["-no-acdc-low-degree", "-acdc-lazy", "-acdc-lk-cache"])
                    self.assertEqual(r_bmo_plain.returncode, 30, r_bmo_plain.stdout + r_bmo_plain.stderr)
                    self.assertEqual(r_bmo_gated.returncode, 30, r_bmo_gated.stdout + r_bmo_gated.stderr)
                    self.assertIn("c acdc-min-soft-pct:", r_bmo_gated.stdout)
                    self.assertNotIn("c acdc-lazy ", r_bmo_gated.stdout)
                    for stat in ("conflicts", "decisions", "propagations"):
                        self.assertEqual(parse_stat(r_bmo_gated.stdout, stat), parse_stat(r_bmo_plain.stdout, stat))

                    # 4. CLI refusal without -acdc-encode or -acdc-lazy
                    r_bad = run_solver(binary, p_sparse, ["-no-acdc-low-degree", "-acdc-min-soft-pct=1"])
                    self.assertEqual(r_bad.returncode, 1, r_bad.stdout + r_bad.stderr)


if __name__ == "__main__":
    unittest.main()
