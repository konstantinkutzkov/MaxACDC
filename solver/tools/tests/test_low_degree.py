"""Check the low-degree preprocessor through both solver CLIs and their original-input models."""

import gzip
import itertools
import json
from pathlib import Path
import random
import subprocess
import sys
import tempfile
import unittest

SOLVER = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(SOLVER / "tools"))

import brute
import check
import wcnf


def binary(name):
    return SOLVER / name / "code" / "simp" / (name + "_release")


def read_stats(output):
    return [json.loads(line.removeprefix("c low-degree ")) for line in output.splitlines()
            if line.startswith("c low-degree {")]


class LowDegreeTests(unittest.TestCase):
    def run_case(self, name, instance, flags=(), legacy=False, proof_only=False):
        executable = binary(name)
        if not executable.is_file():
            self.skipTest(f"build {name}_release to run CLI tests")
        expected = brute.solve(instance, max_vars=9)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "input.wcnf"
            with path.open("w") as fp:
                if legacy:
                    top = instance.total_soft_weight() + 1
                    clauses = [(top, c) for c in instance.hard] + instance.soft
                    print("p wcnf", instance.num_vars, len(clauses), top, file=fp)
                    for weight, clause in clauses:
                        print(weight, *clause, 0, file=fp)
                else:
                    wcnf.write_wcnf(instance, fp)
            run = subprocess.run([str(executable), *flags, str(path)], text=True,
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=10)
        if proof_only and not any(line.startswith("v ") for line in run.stdout.splitlines()):
            self.assertIn(run.returncode, (20, 30), run.stdout)
            self.assertIn("Could not improve the input UB", run.stdout)
        else:
            self.assertEqual(run.returncode, 20 if expected["status"] == "UNSATISFIABLE" else 30, run.stdout)
            self.assertEqual(check.check_output(instance, run.stdout, expected), [], run.stdout)
        return read_stats(run.stdout)

    def test_omitted_top_stays_on_the_wcnf_header_line(self):
        for name, weights in (("maxacdc", (1, 1)), ("wmaxacdc", (2, 3))):
            instance = wcnf.Instance(1, [], [(weights[0], (1,)), (weights[1], (-1,))])
            expected = brute.solve(instance)
            body = f"{weights[0]} 1 0\n{weights[1]} -1 0\n".encode()
            release = binary(name)
            for executable in (release, release.with_name(name)):
                if not executable.is_file():
                    continue
                for ending in (b"\r\n", b" \t\n", b"\t100\r\n"):
                    with self.subTest(solver=executable.name, ending=ending), tempfile.TemporaryDirectory() as tmp:
                        path = Path(tmp) / "input.wcnf"
                        path.write_bytes(b"p wcnf 1 2" + ending + body)
                        run = subprocess.run([str(executable), str(path)], text=True, capture_output=True, timeout=10)
                        self.assertEqual(run.returncode, 30, run.stdout + run.stderr)
                        self.assertEqual(check.check_output(instance, run.stdout, expected), [], run.stdout)

    def test_unweighted_legacy_top_and_clause_weights_use_the_full_input_range(self):
        release = binary("maxacdc")
        if not release.is_file():
            self.skipTest("build maxacdc_release to run CLI tests")
        top = 2**32 + 1
        cases = [
            (top, 1, 1, 30, "o 1"),
            (top, top, 2**64 - 1, 20, "s UNSATISFIABLE"),
            (2**64 - 1, top, 1, 3, "unit-weight"),
            (2**64, 1, 1, 3, "64-bit"),
            (top, 2**64, 1, 3, "64-bit"),
        ]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "input.wcnf"
            for threshold, pos, neg, code, expected in cases:
                path.write_text(f"p wcnf 1 2 {threshold}\n{pos} 1 0\n{neg} -1 0\n")
                for executable in filter(Path.is_file, (release, release.with_name("maxacdc"))):
                    for mode in ("-acdc-low-degree", "-no-acdc-low-degree"):
                        with self.subTest(top=threshold, pos=pos, neg=neg, binary=executable.name, mode=mode):
                            run = subprocess.run([str(executable), mode, str(path)], text=True,
                                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=10)
                            self.assertEqual(run.returncode, code, run.stdout)
                            self.assertIn(expected, run.stdout)

    def test_offsets_and_reverse_reconstruction_after_cascade(self):
        # A chain forces alternating values. The contradictory last pair adds a fixed cost.
        hard = [(a, a + 1) for a in range(1, 6)] + [(-a, -a - 1) for a in range(1, 6)]
        for name, weight in (("maxacdc", 1), ("wmaxacdc", 6)):
            instance = wcnf.Instance(6, hard, [(weight, (1,)), (weight, (6,)), (weight, (-6,))])
            for legacy in (False, True):
                for extra in ([], ["-acdc-encode"]):
                    with self.subTest(solver=name, legacy=legacy, extra=extra):
                        stats, = self.run_case(name, instance, extra, legacy)
                        self.assertEqual(stats["eliminated"], 6)
                        self.assertEqual(stats["offset"], weight)
            self.assertEqual(self.run_case(name, instance, ["-no-acdc-low-degree"]), [])

    def test_global_preprocessing_switch_and_explicit_override(self):
        instance = wcnf.Instance(2, [(-1, 2), (1, -2)], [(1, (1,)), (1, (-2,))])
        for name in ("maxacdc", "wmaxacdc"):
            for flags, projects in [
                    (["-no-pre"], False),
                    (["-acdc-low-degree", "-no-pre"], True),
                    (["-no-pre", "-acdc-low-degree", "-no-acdc-low-degree"], False),
                    (["-no-pre", "-no-acdc-low-degree", "-acdc-low-degree"], True)]:
                with self.subTest(solver=name, flags=flags):
                    stats = self.run_case(name, instance, flags)
                    self.assertEqual([s["eliminated"] for s in stats], [2] if projects else [])

    def test_drup_uses_original_formula(self):
        instance = wcnf.Instance(1, [(1,), (-1,)], [(1, (1,))])
        for name in ("maxacdc", "wmaxacdc"):
            with self.subTest(solver=name), tempfile.TemporaryDirectory() as tmp:
                proof = Path(tmp) / "original.drup"
                self.assertEqual(self.run_case(name, instance, ["-drup", f"-drup-file={proof}"]), [])
                self.assertGreater(proof.stat().st_size, 0)

    def test_every_boundary_assignment_in_mixed_arity_formula(self):
        # 2,3,4,5 share a long clause and cannot be projected. Variable 1 has exactly
        # two neighbors. Its first two hard clauses rule out boundary 2=3=false.
        # Two different ternary scopes reference the same boundary pair. The
        # repeated clauses and literals on the first scope must retain multiplicity.
        hard = [(1, 2, 2, 3), (-1, 2, 3), (6, -2, -3), (2, 3, 4, 5), (1, -1, 4, 5)]
        for name, weight in (("maxacdc", 1), ("wmaxacdc", 7)):
            soft = [(weight, (1,)), (1, (-1, -2)), (1, (-1, -2)), (1, (-1, -3)),
                    (weight, (1, -2, -3)), (weight, (1, -2, -3)), (1, (-6,))]
            for x, y in itertools.product((False, True), repeat=2):
                pins = [(2 if x else -2,), (3 if y else -3,)]
                instance = wcnf.Instance(6, hard + pins, soft)
                with self.subTest(solver=name, x=x, y=y):
                    self.run_case(name, instance, ["-acdc-low-degree", "-acdc-encode"])

    def test_soft_single_neighbor_and_empty_kernel(self):
        # With no hard clauses, choose opposite values. Only variable 1 has
        # unary preferences; one opposing unit must be paid.
        for name, weight in (("maxacdc", 1), ("wmaxacdc", 11)):
            soft = [(weight, (1, 2)), (weight, (-1, -2)),
                    (weight, (1,)), (weight, (1,)), (weight, (-1,))]
            instance = wcnf.Instance(2, [], soft)
            for legacy in (False, True):
                with self.subTest(solver=name, legacy=legacy):
                    stats, = self.run_case(name, instance, ["-acdc-low-degree"], legacy)
                    self.assertEqual(stats["eliminated"], 2)
                    self.assertEqual(stats["offset"], weight)

    def test_unweighted_input_can_induce_nonunit_residual_weights(self):
        # 1 = (2 AND 3). Three copies of its soft unit give a conditional cost of
        # three in each boundary row other than (true, true).
        gate = [(-1, 2), (-1, 3), (1, -2, -3), (2, 3, 4, 5)]
        for x, y in itertools.product((False, True), repeat=2):
            pins = [(2 if x else -2,), (3 if y else -3,)]
            instance = wcnf.Instance(5, gate + pins, [(1, (1,))] * 3)
            with self.subTest(x=x, y=y):
                self.run_case("maxacdc", instance, ["-acdc-low-degree"])

    def test_infeasible_local_table_empty_cost_and_gaps_in_ids(self):
        for name in ("maxacdc", "wmaxacdc"):
            bad = [(a, b) for a in (1, -1) for b in (2, -2)]
            cases = [wcnf.Instance(2, bad, [(1, (1,))]),
                     wcnf.Instance(2, [()], [(1, (2,))]),
                     wcnf.Instance(7, [(7,)], [(1, ()), (1, (-7,)), (1, (3, -3))])]
            for legacy in (False, True):
                for case, instance in enumerate(cases):
                    with self.subTest(solver=name, case=case, legacy=legacy):
                        self.run_case(name, instance, ["-acdc-low-degree"], legacy)

    def test_input_upper_bound_includes_eliminated_cost(self):
        # The K4 survives projection. The contradictory pair on 5 adds one offset.
        edges = [(-a, -b) for a, b in itertools.combinations(range(1, 5), 2)]
        for name, weight in (("maxacdc", 1), ("wmaxacdc", 3)):
            soft = [(weight, (v,)) for v in range(1, 6)] + [(weight, (-5,))]
            instance = wcnf.Instance(5, edges, soft)
            optimum = brute.solve(instance)["cost"]
            for distance in (0, 1):
                flags = ["-acdc-low-degree", f"-init-ub={optimum + distance}"]
                with self.subTest(solver=name, distance=distance):
                    self.run_case(name, instance, flags, proof_only=distance == 0)
            self.run_case(name, instance, ["-acdc-low-degree", f"-init-lb={optimum}"])

    def test_large_weights_and_legacy_declared_unused_variables(self):
        # All four boundary rows survive, with nonuniform weights above 32 bits.
        weight = 2**38
        instance = wcnf.Instance(9, [(2, 3, 4, 5)],
                                 [(weight + 7, (1,)), (weight + 2, (-1,)),
                                  (weight, (1, 2)), (weight + 1, (-1, -2, 3)),
                                  (2, (-3,)), (1, (2,))])
        self.run_case("wmaxacdc", instance, ["-acdc-low-degree"], legacy=True)

    def test_weighted_lexicographic_layers_reuse_the_projection(self):
        # Eliminating 5 changes the weight on 4. The surviving weights still form
        # lexicographic layers, for which the weighted executable recreates its solver.
        instance = wcnf.Instance(5, [(-1, -2, -3, -4), (5, -4), (-5, 4)],
                                 [(1000, (1,)), (100, (2,)), (10, (3,)), (1, (4,)), (5, (5,))])
        stats, = self.run_case("wmaxacdc", instance, ["-acdc-low-degree", "-acdc-encode"])
        self.assertEqual(stats["eliminated"], 1)

    def test_compressed_input_and_unweighted_stdin(self):
        contents = "h -1 2 0\nh 1 -2 0\n1 1 0\n1 -2 0\n"
        instance = wcnf.parse(contents)
        expected = brute.solve(instance)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "input.wcnf.gz"
            path.write_bytes(gzip.compress(contents.encode()))
            for name, stdin in (("maxacdc", False), ("wmaxacdc", False), ("maxacdc", True)):
                with self.subTest(solver=name, stdin=stdin):
                    executable = binary(name)
                    if not executable.is_file():
                        self.skipTest(f"build {name}_release to run CLI tests")
                    cmd = [str(executable), "-acdc-low-degree"]
                    if not stdin:
                        cmd.append(str(path))
                    run = subprocess.run(cmd, input=contents if stdin else None, text=True,
                                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=10)
                    self.assertEqual(run.returncode, 30, run.stdout)
                    self.assertEqual(check.check_output(instance, run.stdout, expected), [], run.stdout)

    def test_random_small_mixed_instances(self):
        rng = random.Random(28112026)
        for name in ("maxacdc", "wmaxacdc"):
            for index in range(30):
                hard = []
                soft = []
                # Variable 1 repeatedly exercises degree 2. It can occur with
                # both 2 and 3 in a ternary clause even when the rest is dense.
                for _ in range(16):
                    scope = range(1, 4) if rng.randrange(2) else range(2, 8)
                    variables = rng.sample(scope, rng.randint(1, min(4, len(scope))))
                    clause = tuple(v if rng.randrange(2) else -v for v in variables)
                    if rng.randrange(3):
                        weight = 1 if name == "maxacdc" else rng.randint(1, 9)
                        soft.append((weight, clause))
                    else:
                        hard.append(clause)
                instance = wcnf.Instance(7, hard, soft)
                # Legacy headers declare unused variables explicitly.
                if not index % 2:
                    instance.num_vars = max(abs(v) for clause in hard + [c for _, c in soft] for v in clause)
                with self.subTest(solver=name, index=index):
                    self.run_case(name, instance, ["-acdc-low-degree"], legacy=bool(index % 2))


if __name__ == "__main__":
    unittest.main()
