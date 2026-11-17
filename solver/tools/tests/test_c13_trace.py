"""Tests of the trace reader tools/analysis/c13_trace.py (C13, step 7a).

The trace is written by the fork (maxacdc/code/core/AcdcTrace.cc) and read by
the tool. Run from solver/:  python3 -m unittest discover -s tools/tests
"""

from __future__ import annotations

import gzip
import json
import random
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SOLVER = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(SOLVER / "tools" / "analysis"))
sys.path.insert(0, str(SOLVER / "tools"))

import c13_trace as T  # noqa: E402

BINARY = SOLVER / "maxacdc" / "code" / "simp" / "maxacdc"


def u(v: int) -> bytes:
    out = bytearray()
    while v >= 0x80:
        out.append((v & 0x7F) | 0x80)
        v >>= 7
    out.append(v)
    return bytes(out)


def clause(lits) -> bytes:
    return u(len(lits)) + b"".join(u(l) for l in lits)


def a_rec(lits) -> bytes:
    return b"A" + T.clause_hash(lits).to_bytes(8, "little") + clause(lits)


def r_rec(lits) -> bytes:
    return b"R" + T.clause_hash(lits).to_bytes(8, "little")


def c_rec(call, level, prefix, new) -> bytes:
    return b"C" + u(call) + u(level) + u(prefix) + u(len(new)) + b"".join(u(l) for l in new)


def k_rec(call, kind, used, assumed, group, learned, expl) -> bytes:
    return (b"K" + u(call) + u(kind) + u(used) + u(assumed + 1) + u(len(group)) + b"".join(u(l) for l in group)
            + u(len(learned)) + b"".join(u(l) for l in learned) + u(len(expl)) + b"".join(clause(e) for e in expl))


def t_rec(fields) -> bytes:
    return b"T" + u(len(fields)) + b"".join(u(f) for f in fields)


def write_gz(path, payload: bytes):
    with gzip.open(path, "wb") as f:
        f.write(T.MAGIC + payload)


def small_trace(tmp: Path, mutate=None) -> Path:
    """A trace of two calls: D0 of two clauses, a group that used a constraint, an unused group, a fix."""
    parts = [
        b"H" + u(8),
        a_rec((0, 2)), a_rec((1, 5)), b"Z",
        c_rec(1, 0, 0, (0, 3, 4)),
        a_rec((2, 4, 6)),
        k_rec(1, 0, 1, 6, (6, 9), (), [(2, 7, 9)]),
        k_rec(1, 0, 0, 8, (8, 11), (), []),
        c_rec(2, 1, 2, (7,)),
        r_rec((2, 4, 6)),
        k_rec(2, 1, 1, 6, (), (3, 5), [(2, 4)]),
        k_rec(2, 2, 0, 6, (), (13,), []),
    ]
    fields = [2, 4, 2, 4, 2, 4, 2, 2, 1, 1, 2, 2, 3, 1, 16]  # see T.FIELDS
    parts.append(t_rec(fields))
    if mutate:
        parts = mutate(parts)
    path = tmp / "t.gz"
    write_gz(path, b"".join(parts))
    return path


class ReaderTest(unittest.TestCase):
    def test_records_round_trip(self):
        with tempfile.TemporaryDirectory() as d:
            recs = list(T.records(T.read_bytes(small_trace(Path(d)))))
        self.assertEqual(recs[0], ("H", 8))
        self.assertEqual(recs[1][0], "A")
        self.assertEqual(recs[1][2], (0, 2))
        self.assertIn(("Z",), recs)
        c = [r for r in recs if r[0] == "C"]
        self.assertEqual(c[0], ("C", 1, 0, 0, (0, 3, 4)))
        self.assertEqual(c[1], ("C", 2, 1, 2, (7,)))
        k = [r for r in recs if r[0] == "K"]
        self.assertEqual(k[0], ("K", 1, 0, 1, 6, (6, 9), (), ((2, 7, 9),)))
        self.assertEqual(k[2][2], 1)  # a fix
        self.assertEqual(k[2][6], (3, 5))
        self.assertEqual(k[3][2], 2)  # a unit
        self.assertEqual(recs[-1][0], "T")

    def test_consistent_trace_has_no_problems(self):
        with tempfile.TemporaryDirectory() as d:
            summary, problems = T.summarize(small_trace(Path(d)))
        self.assertEqual(problems, [])
        self.assertEqual(summary["d0_clauses"], 2)
        self.assertEqual(summary["database_end"], 2)  # three clauses added, one removed
        self.assertEqual((summary["groups"], summary["fixes"], summary["units"]), (2, 1, 1))
        self.assertEqual(summary["logged_used"], 2)

    def test_more_variables_announced_later(self):
        # the encodings of the bound add variables during the search; 'H' is written again before the records that use them
        def more(parts):
            trailer = t_rec([2, 4, 2, 4, 2, 4, 2, 2, 1, 1, 2, 2, 4, 1, 16])  # four clauses were added
            return parts[:5] + [b"H" + u(12), a_rec((9, 11))] + parts[5:-1] + [trailer]

        with tempfile.TemporaryDirectory() as d:
            summary, problems = T.summarize(small_trace(Path(d), more))
        self.assertEqual(summary["variables"], 12)
        self.assertEqual(problems, [])
        # a literal of a variable that has not been announced is a problem
        def unannounced(parts):
            return parts[:5] + [a_rec((9, 11))] + parts[5:4 + 3] + [k_rec(1, 0, 0, 6, (30, 9), (), [])] + parts[7:]

        with tempfile.TemporaryDirectory() as d:
            summary, problems = T.summarize(small_trace(Path(d), unannounced))
        self.assertTrue(any("out of range" in p for p in problems), problems)

    def test_hash_does_not_depend_on_the_order(self):
        rng = random.Random(3)
        for _ in range(100):
            lits = rng.sample(range(200), rng.randint(2, 9))
            shuffled = lits[:]
            rng.shuffle(shuffled)
            self.assertEqual(T.clause_hash(lits), T.clause_hash(shuffled))
        self.assertNotEqual(T.clause_hash((1, 2)), T.clause_hash((1, 3)))
        self.assertNotEqual(T.clause_hash((1, 2)), T.clause_hash((1, 2, 2)))

    def test_hash_agrees_with_the_solver(self):
        # three clauses of D0 of the trace of pm1s_80.1 (seed 1), with the hashes the C++ code wrote
        for h, lits in [(0xE2F513BB5E9FAC11, (1, 157, 183)), (0x20471F5EF4748616, (1, 62, 175)),
                        (0x065B4F07A6BA0A5C, (1, 82, 163))]:
            self.assertEqual(T.clause_hash(lits), h)
            self.assertEqual(T.clause_hash(tuple(reversed(lits))), h)

    def test_a_trace_that_was_cut_short(self):
        with tempfile.TemporaryDirectory() as d:
            path = small_trace(Path(d))
            payload = gzip.open(path, "rb").read()
            cut = payload[:-12]  # inside the trailer and the last record
            write_gz(path, cut[5:])
            summary, problems = T.summarize(path)
        self.assertTrue(any("trailer" in p for p in problems))
        self.assertEqual(summary["d0_clauses"], 2)

    def test_a_gzip_stream_cut_short(self):
        with tempfile.TemporaryDirectory() as d:
            path = small_trace(Path(d))
            raw = path.read_bytes()
            path.write_bytes(raw[:len(raw) // 2])  # the compressed stream itself is cut
            data = T.read_bytes(path)
            list(T.records(data))  # does not raise
            summary, problems = T.summarize(path)
        self.assertTrue(problems)

    def test_problems_are_found(self):
        def remove_unknown(parts):
            return parts[:4] + [r_rec((9, 11))] + parts[4:]

        def long_prefix(parts):
            return parts[:8] + [c_rec(2, 1, 50, (7,))] + parts[9:]

        def wrong_trailer(parts):
            return parts[:-1] + [t_rec([2, 4, 2, 4, 2, 5, 2, 2, 1, 1, 2, 2, 3, 1, 16])]

        def group_without_literals(parts):
            return parts[:6] + [k_rec(1, 0, 0, 8, (), (), [])] + parts[6:]

        def literal_out_of_range(parts):
            return parts[:6] + [k_rec(1, 0, 0, 8, (8, 99), (), [])] + parts[6:]

        for mutate, word in [(remove_unknown, "removed"), (long_prefix, "prefix"), (wrong_trailer, "trailer logged"),
                             (group_without_literals, "without soft literals"), (literal_out_of_range, "out of range")]:
            with tempfile.TemporaryDirectory() as d:
                summary, problems = T.summarize(small_trace(Path(d), mutate))
            self.assertTrue(any(word in p for p in problems), (word, problems))

    def test_bad_hash_is_found(self):
        def bad(parts):
            broken = bytearray(parts[1])
            broken[3] ^= 0xFF
            return [parts[0], bytes(broken)] + parts[2:]

        with tempfile.TemporaryDirectory() as d:
            summary, problems = T.summarize(small_trace(Path(d), bad))
        self.assertTrue(any("hash" in p for p in problems), problems)

    def test_comparison_with_the_solver_statistics(self):
        with tempfile.TemporaryDirectory() as d:
            summary, _ = T.summarize(small_trace(Path(d)))
        stats = {"lk_calls": 2, "lk_contras": 4, "lk_contras_used": 2}
        self.assertEqual(T.compare_stats(summary, stats), [])
        stats["lk_contras_used"] = 3
        self.assertTrue(T.compare_stats(summary, stats))
        line = 'c acdc-fixed ' + json.dumps({"lk_calls": 7})
        self.assertEqual(T.solver_stats("c x\n" + line + "\ns OPTIMUM FOUND\n"), {"lk_calls": 7})


@unittest.skip("C21 (17 Nov): -acdc-fixed, -acdc-lookahead and -acdc-trace were removed; their code is at the tag acdc-fixed-last")
class SolverTraceTest(unittest.TestCase):
    """The fork's own trace of small random Max 2-SAT instances is consistent, and the search does not change."""

    def test_traces_of_random_instances(self):
        import fuzz

        used_any = 0
        for i in range(25):
            rng = random.Random(1_000_003 + i)
            inst = fuzz.random_instance(rng, 20, True, True)
            with tempfile.TemporaryDirectory() as d:
                wcnf = Path(d) / "i.wcnf"
                wcnf.write_text(fuzz.instance_text(inst))
                trace = Path(d) / "i.trace.gz"
                base = [str(BINARY), "-acdc-fixed", "-acdc-lookahead", "-rnd-seed=1"]
                plain = subprocess.run(base + [str(wcnf)], capture_output=True, text=True, timeout=60)
                traced = subprocess.run(base + [f"-acdc-trace={trace}", str(wcnf)], capture_output=True, text=True, timeout=60)
                self.assertEqual(plain.returncode, traced.returncode)
                self.assertEqual([l for l in plain.stdout.splitlines() if l.startswith(("o ", "s ", "v "))],
                                 [l for l in traced.stdout.splitlines() if l.startswith(("o ", "s ", "v "))])
                if not trace.exists():  # solved before the search: no trace
                    continue
                summary, problems = T.summarize(trace)
                problems += T.compare_stats(summary, T.solver_stats(traced.stdout))
                self.assertEqual(problems, [], f"instance {i}")
                used_any += summary["logged_used"]
        self.assertGreater(used_any, 0, "no instance had a contradiction that used a constraint")


if __name__ == "__main__":
    unittest.main()
