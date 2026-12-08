"""Tests for the lazy conflict-only constraint evaluator (-acdc-lazy)."""

import json
from pathlib import Path
import random
import subprocess
import sys
import tempfile
import unittest

SOLVER = Path(__file__).resolve().parents[2]
FIXTURES = SOLVER / "tests" / "data"
BINARIES = [SOLVER / "maxacdc" / "code" / "simp" / exe for exe in ("maxacdc_release", "maxacdc")]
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


def parse_counters(output):
    out = {}
    for key in ("conflicts", "decisions", "propagations"):
        for line in output.splitlines():
            if line.startswith(f"c {key}"):
                out[key] = int(line.split(":")[1].strip().split()[0])
                break
    return out


def random_mixed_instance(seed, n_vars=14, n_hard=8, n_soft=44):
    rng = random.Random(seed)
    hard = []
    soft = []
    for _ in range(n_hard):
        k = rng.choice([2, 2, 3, 4])
        vs = rng.sample(range(1, n_vars + 1), k)
        hard.append(tuple(v if rng.random() < 0.5 else -v for v in vs))
    for _ in range(n_soft):
        k = rng.choice([1, 2, 2, 3, 4])
        vs = rng.sample(range(1, n_vars + 1), k)
        soft.append((1, tuple(v if rng.random() < 0.5 else -v for v in vs)))
    return wcnf.Instance(num_vars=n_vars, hard=hard, soft=soft)


@unittest.skipUnless(any(binary.exists() for binary in BINARIES), "build MaxACDC to test -acdc-lazy")
class LazyEvaluatorTest(unittest.TestCase):
    def test_cli_refusals(self):
        binary = next(b for b in BINARIES if b.is_file())
        fixture = FIXTURES / "c53_all_soft_violated.wcnf"
        bad_flag_sets = [
            ["-acdc-lazy"],
            ["-acdc-encode", "-acdc-lazy-every=2"],
            ["-acdc-encode", "-acdc-lazy-promote=0"],
            ["-acdc-encode", "-acdc-lazy-promote=1"],
            ["-acdc-encode", "-acdc-lazy-promote-cap=32"],
            ["-acdc-encode", "-acdc-lazy-pre-lk"],
            ["-acdc-encode", "-no-acdc-lazy-pre-lk"],
            ["-acdc-encode", "-acdc-lazy-lk"],
            ["-acdc-encode", "-no-acdc-lazy-lk"],
            ["-acdc-encode", "-acdc-lazy-pre-prop"],
            ["-acdc-encode", "-no-acdc-lazy-pre-prop"],
            ["-acdc-encode", "-acdc-lazy", "-acdc-warm=1"],
            ["-acdc-encode", "-acdc-lazy", "-drup"],
            ["-acdc-encode", "-acdc-lazy", "-acdc-budget=1"],
            ["-acdc-encode", "-acdc-lazy", "-acdc-nonstrict", "-acdc-nonstrict-budget=1"],
            ["-acdc-encode", "-acdc-lazy", "-acdc-encode-dump"],
            ["-acdc-encode", "-acdc-lazy", "-acdc-lazy-promote-cap=16"],
            ["-acdc-encode", "-acdc-lazy-lift"],
            ["-acdc-encode", "-no-acdc-lazy-lift"],
            ["-acdc-encode", "-acdc-lazy-swap"],
            ["-acdc-encode", "-no-acdc-lazy-swap"],
            ["-acdc-encode", "-acdc-lazy-on-conflict"],
            ["-acdc-encode", "-no-acdc-lazy-on-conflict"],
            ["-acdc-encode", "-acdc-lazy-polish"],
            ["-acdc-encode", "-no-acdc-lazy-polish"],
        ]
        for flags in bad_flag_sets:
            with self.subTest(flags=flags):
                res = run_solver(binary, fixture, flags)
                self.assertEqual(res.returncode, 1, res.stdout + res.stderr)

    def test_hard_unsat_and_all_soft_violated_fixtures(self):
        unsat_path = FIXTURES / "c53_encoder_hard_unsat.wcnf"
        unsat_inst = wcnf.read(str(unsat_path))
        unsat_opt = brute.solve(unsat_inst)
        all_soft = FIXTURES / "c53_all_soft_violated.wcnf"
        all_soft_inst = wcnf.read(str(all_soft))
        all_soft_opt = brute.solve(all_soft_inst)

        for binary in filter(Path.is_file, BINARIES):
            for mode in (
                ["-no-acdc-low-degree", "-acdc-encode", "-acdc-lazy"],
                ["-no-acdc-low-degree", "-acdc-encode", "-acdc-lazy", "-acdc-nonstrict"],
                ["-acdc-encode", "-acdc-lazy", "-acdc-nonstrict"],
            ):
                with self.subTest(binary=binary.name, mode=mode):
                    res_u = run_solver(binary, unsat_path, mode)
                    self.assertEqual(res_u.returncode, 20, res_u.stdout + res_u.stderr)
                    self.assertEqual(check.check_output(unsat_inst, res_u.stdout, unsat_opt), [])

                    res_s = run_solver(binary, all_soft, mode)
                    self.assertEqual(res_s.returncode, 30, res_s.stdout + res_s.stderr)
                    self.assertEqual(check.check_output(all_soft_inst, res_s.stdout, all_soft_opt), [])

    def test_exactness_on_mixed_long_clauses_and_escapes(self):
        """Exercise long soft clauses (conj/disj), hard escapes, strict+nonstrict, and every>1."""
        instances = [random_mixed_instance(seed) for seed in range(1, 31)]
        optima = [brute.solve(inst) for inst in instances]
        total_lazy_conflicts = 0
        total_h = 0
        total_s = 0
        with tempfile.TemporaryDirectory() as tmp:
            paths = []
            for idx, inst in enumerate(instances):
                p = Path(tmp) / f"inst_{idx}.wcnf"
                with p.open("w") as f:
                    wcnf.write_wcnf(inst, f)
                paths.append(p)
            for binary in filter(Path.is_file, BINARIES):
                for flags in (
                    ["-no-acdc-low-degree", "-acdc-encode", "-acdc-lazy", "-acdc-nonstrict"],
                    ["-no-acdc-low-degree", "-acdc-encode", "-acdc-lazy", "-acdc-nonstrict", "-acdc-lazy-promote=1"],
                    ["-no-acdc-low-degree", "-acdc-encode", "-acdc-lazy", "-acdc-nonstrict", "-acdc-lazy-promote=0", "-acdc-lazy-every=2"],
                ):
                    for inst, opt, p in zip(instances, optima, paths):
                        res = run_solver(binary, p, flags)
                        expected_rc = 20 if opt["status"] == "UNSATISFIABLE" else 30
                        self.assertEqual(res.returncode, expected_rc, res.stdout + res.stderr)
                        self.assertEqual(check.check_output(inst, res.stdout, opt), [])
                        rec = parse_json_line(res.stdout, "c acdc-lazy ")
                        self.assertIsNotNone(rec)
                        total_lazy_conflicts += rec["conflicts"]
                        total_h += rec["h_clauses"]
                        total_s += rec["s_clauses"]
        self.assertGreater(total_h, 0, "expected hard-clause escapes to be exercised")
        self.assertGreater(total_s, 0, "expected long soft clauses (conj/disj) to be exercised")
        self.assertGreater(total_lazy_conflicts, 0, "expected lazy conflicts to fire on test batch")

    def test_zero_lazy_cuts_matches_plain_search(self):
        """When -acdc-lazy has no constraints to fire, search counters match plain MaxCDCL."""
        lines = ["p wcnf 8 24 100"]
        edges = [(1, 2), (2, 3), (3, 4), (4, 5), (5, 6), (6, 7), (7, 8), (8, 1), (1, 5), (2, 6), (3, 7), (4, 8)]
        for u, v in edges:
            lines.append(f"1 {u} {v} 0")
            lines.append(f"1 -{u} -{v} 0")
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "maxcut8.wcnf"
            p.write_text("\n".join(lines) + "\n")
            for binary in filter(Path.is_file, BINARIES):
                with self.subTest(binary=binary.name):
                    plain = run_solver(binary, p, ["-no-acdc-low-degree"])
                    lazy_empty = run_solver(
                        binary,
                        p,
                        ["-no-acdc-low-degree", "-acdc-encode", "-acdc-max-delay=0", "-acdc-lazy"],
                    )
                    self.assertEqual(plain.returncode, 30)
                    self.assertEqual(lazy_empty.returncode, 30)
                    rec = parse_json_line(lazy_empty.stdout, "c acdc-lazy ")
                    self.assertEqual(rec["cons"], 0)
                    self.assertEqual(rec["conflicts"], 0)
                    self.assertEqual(parse_counters(plain.stdout), parse_counters(lazy_empty.stdout))

    def test_lazy_cuts_fire_on_maxcut_graph(self):
        """On a small 6-regular Max-Cut graph with triangles, lazy strict+nonstrict cuts fire and match the optimum."""
        # 17-vertex 6-regular circulant graph C(17, {1, 2, 3}) has many triangles (high frustration).
        n = 17
        edges = []
        for i in range(n):
            for step in (1, 2, 3):
                j = (i + step) % n
                if i < j:
                    edges.append((i + 1, j + 1))
        lines = [f"p wcnf {n} {2 * len(edges)} 1000"]
        for u, v in edges:
            lines.append(f"1 {u} {v} 0")
            lines.append(f"1 -{u} -{v} 0")
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "circ17.wcnf"
            p.write_text("\n".join(lines) + "\n")
            inst = wcnf.read(str(p))
            opt = brute.solve(inst)
            for binary in filter(Path.is_file, BINARIES):
                with self.subTest(binary=binary.name):
                    res = run_solver(
                        binary,
                        p,
                        ["-no-acdc-low-degree", "-acdc-encode", "-acdc-lazy", "-acdc-nonstrict"],
                    )
                    self.assertEqual(res.returncode, 30)
                    self.assertEqual(check.check_output(inst, res.stdout, opt), [])
                    rec = parse_json_line(res.stdout, "c acdc-lazy ")
                    self.assertEqual(rec["strict"], n)
                    self.assertEqual(rec["nonstrict"], n)
                    self.assertEqual(rec["on_conflict"], 1)
                    self.assertEqual(rec["polish"], 1)
                    self.assertGreater(rec["conflicts"] + rec["polish_flips"], 0)

                    res_eager = run_solver(
                        binary,
                        p,
                        [
                            "-no-acdc-low-degree",
                            "-acdc-encode",
                            "-acdc-lazy",
                            "-acdc-nonstrict",
                            "-no-acdc-lazy-on-conflict",
                            "-no-acdc-lazy-polish",
                        ],
                    )
                    self.assertEqual(res_eager.returncode, 30)
                    self.assertEqual(check.check_output(inst, res_eager.stdout, opt), [])
                    rec_eager = parse_json_line(res_eager.stdout, "c acdc-lazy ")
                    self.assertGreater(rec_eager["conflicts"] + rec_eager["lk_confl"], 0)
                    self.assertGreater(rec_eager["lk_checks"], 0)

    def test_default_lazy_is_dual_role(self):
        """Default -acdc-lazy enables Dual-Role Dominance (on_conflict + polish) alongside pre_lk/lk/pre_prop."""
        binary = next(b for b in BINARIES if b.is_file())
        fixture = FIXTURES / "c53_all_soft_violated.wcnf"
        res = run_solver(binary, fixture, ["-no-acdc-low-degree", "-acdc-encode", "-acdc-lazy"])
        self.assertEqual(res.returncode, 30, res.stdout + res.stderr)
        rec = parse_json_line(res.stdout, "c acdc-lazy ")
        self.assertIsNotNone(rec, res.stdout)
        self.assertEqual(rec["pre_lk"], 1)
        self.assertEqual(rec["lk"], 1)
        self.assertEqual(rec["pre_prop"], 1)
        self.assertEqual(rec["on_conflict"], 1)
        self.assertEqual(rec["polish"], 1)
        self.assertEqual(rec["promote"], 0)

        res_off = run_solver(
            binary,
            fixture,
            [
                "-no-acdc-low-degree",
                "-acdc-encode",
                "-acdc-lazy",
                "-no-acdc-lazy-pre-lk",
                "-no-acdc-lazy-lk",
                "-no-acdc-lazy-pre-prop",
                "-no-acdc-lazy-on-conflict",
                "-no-acdc-lazy-polish",
            ],
        )
        self.assertEqual(res_off.returncode, 30, res_off.stdout + res_off.stderr)
        rec_off = parse_json_line(res_off.stdout, "c acdc-lazy ")
        self.assertIsNotNone(rec_off, res_off.stdout)
        self.assertEqual(rec_off["pre_lk"], 0)
        self.assertEqual(rec_off["lk"], 0)
        self.assertEqual(rec_off["pre_prop"], 0)
        self.assertEqual(rec_off["on_conflict"], 0)
        self.assertEqual(rec_off["polish"], 0)

    def test_lk_cache_and_order_identity(self):
        """Phase 5: -acdc-lk-cache matches -acdc-lk-order bit-for-bit on conflicts & decisions."""
        instances = [random_mixed_instance(seed, n_vars=15, n_hard=8, n_soft=56) for seed in (101, 102, 103, 104)]
        optima = [brute.solve(inst) for inst in instances]
        with tempfile.TemporaryDirectory() as tmp:
            for idx, (inst, opt) in enumerate(zip(instances, optima)):
                p = Path(tmp) / f"lkc_{idx}.wcnf"
                with p.open("w") as f:
                    wcnf.write_wcnf(inst, f)
                want_rc = 20 if opt["status"] == "UNSATISFIABLE" else 30
                for binary in filter(Path.is_file, BINARIES):
                    for base_flags in (
                        ["-no-acdc-low-degree"],
                        ["-no-acdc-low-degree", "-acdc-encode", "-acdc-lazy", "-acdc-nonstrict"],
                        ["-no-acdc-low-degree", "-acdc-encode", "-acdc-nonstrict"],
                    ):
                        with self.subTest(binary=binary.name, idx=idx, base=base_flags):
                            r_ord = run_solver(binary, p, base_flags + ["-acdc-lk-order"])
                            r_cac = run_solver(binary, p, base_flags + ["-acdc-lk-cache"])
                            self.assertEqual(r_ord.returncode, want_rc, r_ord.stdout + r_ord.stderr)
                            self.assertEqual(r_cac.returncode, want_rc, r_cac.stdout + r_cac.stderr)
                            self.assertEqual(check.check_output(inst, r_ord.stdout, opt), [])
                            self.assertEqual(check.check_output(inst, r_cac.stdout, opt), [])
                            self.assertEqual(parse_counters(r_ord.stdout), parse_counters(r_cac.stdout))


    def test_corollary3_lifting(self):
        """Corollary 3 (-acdc-lazy-lift, default on): Tseit2, Pure1H, PureKH, traps, and -no-acdc-lazy-lift."""
        hard = [
            [-5, 1, 2], [5, -1], [5, -2],
            [-6, 2, 3], [6, -2], [6, -3],
            [7, 1, -4],
            [8, -1, 4],
            [9, 3], [9, -4],
            [10, 11, 2],
            [-12, 13, 4], [12, -13], [12, -4], [-13, -4],
        ]
        soft = [(1, [l]) for l in (5, -6, -7, -8, -9, -10, -11, 12, -13)]
        inst = wcnf.Instance(13, hard, soft)
        expected = brute.solve(inst)
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "c3_lift.wcnf"
            with p.open("w") as f:
                wcnf.write_wcnf(inst, f)
            for binary in filter(Path.is_file, BINARIES):
                with self.subTest(binary=binary.name):
                    base = ["-no-acdc-low-degree", "-no-pre", "-acdc-encode", "-acdc-lazy", "-acdc-nonstrict"]
                    r_on = run_solver(binary, p, base)
                    r_off = run_solver(binary, p, base + ["-no-acdc-lazy-lift"])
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
        hard = [
            [-1, -2], [-1, -3], [-2, -3], [1, 2, 3],
            [2, 4, 5],
            [-6, 4, 5], [6, -4], [6, -5],
            [-4, 7], [-5, 8], [-8, -7],
            [-9, -10], [9, -10], [-9, -11], [-10, 11],
        ]
        soft = [
            (1, [1]), (1, [1]), (1, [2]),
            (1, [6]), (1, [-7]), (1, [8]),
            (1, [1, 7, -8]), (1, [-1, 7, 8]),
            (1, [9]), (1, [10]), (1, [11]),
        ]
        inst = wcnf.Instance(11, hard, soft)
        expected = brute.solve(inst)
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "c4_swap.wcnf"
            with p.open("w") as f:
                wcnf.write_wcnf(inst, f)
            for binary in filter(Path.is_file, BINARIES):
                with self.subTest(binary=binary.name):
                    base = ["-no-acdc-low-degree", "-no-pre", "-acdc-encode", "-acdc-lazy", "-acdc-nonstrict"]
                    r_on = run_solver(binary, p, base)
                    r_off = run_solver(binary, p, base + ["-no-acdc-lazy-swap"])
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
        """-acdc-min-soft-pct (default 1.0): plain fallback below threshold, 0 override, boundary, and CLI refusal."""
        hard_sparse = [[i, i + 1] for i in range(1, 120)] + [[-1, -2], [-2, -3], [1, 3]]
        soft_sparse = [(1, [1])]
        inst_sparse = wcnf.Instance(120, hard_sparse, soft_sparse)

        hard_boundary = [[i, i + 1] for i in range(1, 200)] + [[-1, -2]]
        soft_boundary = [(1, [1]), (1, [2])]
        inst_boundary = wcnf.Instance(200, hard_boundary, soft_boundary)

        with tempfile.TemporaryDirectory() as tmp:
            p_sparse = Path(tmp) / "sparse.wcnf"
            p_boundary = Path(tmp) / "boundary.wcnf"
            for p, inst in ((p_sparse, inst_sparse), (p_boundary, inst_boundary)):
                with p.open("w") as f:
                    wcnf.write_wcnf(inst, f)

            for binary in filter(Path.is_file, BINARIES):
                with self.subTest(binary=binary.name):
                    # 1. Default 1.0 gates sparse instance (0.8333%) -> bit-for-bit plain; 0 overrides
                    r_plain = run_solver(binary, p_sparse, ["-no-acdc-low-degree"])
                    r_gated = run_solver(binary, p_sparse, ["-no-acdc-low-degree", "-acdc-encode", "-acdc-lazy", "-acdc-lk-cache"])
                    r_override = run_solver(binary, p_sparse, ["-no-acdc-low-degree", "-acdc-encode", "-acdc-lazy", "-acdc-lk-cache", "-acdc-min-soft-pct=0"])
                    self.assertEqual(r_plain.returncode, 30, r_plain.stdout + r_plain.stderr)
                    self.assertEqual(r_gated.returncode, 30, r_gated.stdout + r_gated.stderr)
                    self.assertEqual(r_override.returncode, 30, r_override.stdout + r_override.stderr)
                    self.assertNotIn("c acdc-min-soft-pct:", r_plain.stdout)
                    self.assertIn("c acdc-min-soft-pct:", r_gated.stdout)
                    self.assertNotIn("c acdc-lazy ", r_gated.stdout)
                    self.assertIn("c acdc-lazy ", r_override.stdout)
                    self.assertNotIn("c acdc-min-soft-pct:", r_override.stdout)
                    self.assertEqual(parse_counters(r_gated.stdout), parse_counters(r_plain.stdout))

                    # 2. Exact boundary 1.0000%: active at default 1%, gated at 1.01%
                    r_b_on = run_solver(binary, p_boundary, ["-no-acdc-low-degree", "-acdc-encode", "-acdc-lazy"])
                    r_b_off = run_solver(binary, p_boundary, ["-no-acdc-low-degree", "-acdc-encode", "-acdc-lazy", "-acdc-min-soft-pct=1.01"])
                    self.assertEqual(r_b_on.returncode, 30, r_b_on.stdout + r_b_on.stderr)
                    self.assertEqual(r_b_off.returncode, 30, r_b_off.stdout + r_b_off.stderr)
                    self.assertIn("c acdc-lazy ", r_b_on.stdout)
                    self.assertNotIn("c acdc-min-soft-pct:", r_b_on.stdout)
                    self.assertIn("c acdc-min-soft-pct:", r_b_off.stdout)
                    self.assertNotIn("c acdc-lazy ", r_b_off.stdout)

                    # 3. CLI refusal without -acdc-encode
                    r_bad = run_solver(binary, p_sparse, ["-no-acdc-low-degree", "-acdc-min-soft-pct=1"])
                    self.assertEqual(r_bad.returncode, 1, r_bad.stdout + r_bad.stderr)

    def test_ungated_lazy_wide_cap(self):
        """Ungated lazy mode (H=0 with -acdc-gate-hard-only) drops multi-lit delay>16 while keeping binary delay<=32."""
        soft = []
        # Case A: v=1 has 18 pos + 18 neg 3-lit soft clauses -> hasMulti=True, base=18 (strict)/19 (ns) > 16 -> dropped.
        for k in range(18):
            a = 2 + 2 * k
            b = 3 + 2 * k
            soft.append((1, [1, a, b]))
            soft.append((1, [-1, -a, -b]))
        # Case B: v=38 has 18 pos + 18 neg binary soft clauses with distinct neighbors (gcd=1) -> hasMulti=False,
        # base=18 (strict)/19 (ns) <= 32 -> kept.
        v_bin = 38
        for k in range(18):
            a = 39 + 2 * k
            b = 40 + 2 * k
            soft.append((1, [v_bin, a]))
            soft.append((1, [-v_bin, b]))
            soft.append((1, [-a, -b]))
        inst = wcnf.Instance(74, [], soft)

        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "wide_h0.wcnf"
            with path.open("w") as f:
                wcnf.write_wcnf(inst, f)

            for binary in filter(Path.is_file, BINARIES):
                with self.subTest(binary=binary.name):
                    r_plain = run_solver(binary, path, ["-no-acdc-low-degree"])
                    r_lazy = run_solver(
                        binary,
                        path,
                        [
                            "-no-acdc-low-degree",
                            "-acdc-encode",
                            "-acdc-lazy",
                            "-acdc-max-delay=5",
                            "-acdc-gate-hard-only",
                            "-acdc-nonstrict",
                        ],
                    )
                    self.assertEqual(r_plain.returncode, 30, r_plain.stdout + r_plain.stderr)
                    self.assertEqual(r_lazy.returncode, 30, r_lazy.stdout + r_lazy.stderr)
                    self.assertEqual(check.check_output(inst, r_plain.stdout, {"status": "OPTIMUM", "cost": 0}), [])
                    self.assertEqual(check.check_output(inst, r_lazy.stdout, {"status": "OPTIMUM", "cost": 0}), [])
                    enc = parse_json_line(r_lazy.stdout, "c acdc-encode ")
                    self.assertEqual(enc["delay_bound"], -1)
                    self.assertEqual(enc["gate_dropped"], 1, enc)
                    self.assertEqual(enc["ns_gate_dropped"], 1, enc)

    def test_zero_acdc_fallback_and_dual_role_flags(self):
        """Zero-ACDC fallback matches plain bit-for-bit even with -acdc-lk-cache; dual-role modes are exact."""
        # Construct an instance with H != empty and -acdc-max-delay=0 so all variables have delay > 0 -> cons=0, units=0.
        hard = [(1, 2), (-1, 3), (2, -3), (3, 4), (-2, -4), (4, 5), (-4, -5), (1, -5)]
        soft = [(1, [v]) for v in range(1, 6)] + [(1, [-v]) for v in range(1, 6)]
        zero_inst = wcnf.Instance(5, hard, soft)
        zero_opt = brute.solve(zero_inst)

        # Mixed instances to verify exactness across default dual-role, eager, and individual toggles.
        mixed = [random_mixed_instance(seed) for seed in range(101, 111)]

        with tempfile.TemporaryDirectory() as tmp:
            p_zero = Path(tmp) / "zero_acdc.wcnf"
            with p_zero.open("w") as f:
                wcnf.write_wcnf(zero_inst, f)

            for binary in filter(Path.is_file, BINARIES):
                with self.subTest(binary=binary.name, case="zero_fallback"):
                    r_plain = run_solver(binary, p_zero, ["-no-acdc-low-degree"])
                    r_lazy = run_solver(
                        binary,
                        p_zero,
                        [
                            "-no-acdc-low-degree",
                            "-acdc-encode",
                            "-acdc-lazy",
                            "-acdc-max-delay=0",
                            "-acdc-gate-hard-only",
                            "-acdc-lk-cache",
                            "-acdc-min-soft-pct=0",
                        ],
                    )
                    self.assertEqual(r_plain.returncode, 30, r_plain.stdout + r_plain.stderr)
                    self.assertEqual(r_lazy.returncode, 30, r_lazy.stdout + r_lazy.stderr)
                    self.assertEqual(check.check_output(zero_inst, r_lazy.stdout, zero_opt), [])
                    laz = parse_json_line(r_lazy.stdout, "c acdc-lazy ")
                    enc = parse_json_line(r_lazy.stdout, "c acdc-encode ")
                    self.assertEqual(laz["cons"], 0, laz)
                    self.assertEqual(enc["units"], 0, enc)
                    self.assertIn("polish_flips", laz)
                    self.assertIn("polish_saved", laz)
                    self.assertEqual(parse_counters(r_lazy.stdout), parse_counters(r_plain.stdout))

                for idx, inst in enumerate(mixed):
                    opt = brute.solve(inst)
                    p = Path(tmp) / f"dual_{idx}.wcnf"
                    with p.open("w") as f:
                        wcnf.write_wcnf(inst, f)
                    for extra in (
                        [],
                        ["-no-acdc-lazy-polish"],
                        ["-no-acdc-lazy-on-conflict"],
                        ["-no-acdc-lazy-on-conflict", "-no-acdc-lazy-polish"],
                    ):
                        with self.subTest(binary=binary.name, idx=idx, extra=extra):
                            res = run_solver(
                                binary,
                                p,
                                [
                                    "-no-acdc-low-degree",
                                    "-acdc-encode",
                                    "-acdc-lazy",
                                    "-acdc-nonstrict",
                                    "-acdc-lk-cache",
                                    *extra,
                                ],
                            )
                            self.assertEqual(res.returncode, 30, res.stdout + res.stderr)
                            self.assertEqual(check.check_output(inst, res.stdout, opt), [])


if __name__ == "__main__":
    unittest.main()
