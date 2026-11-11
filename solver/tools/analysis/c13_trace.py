#!/usr/bin/env python3
"""Reader of the trace of the lookahead's contradictions (C13, step 7a).

The fork writes the trace with

    maxacdc -acdc-fixed -acdc-lookahead -acdc-trace=<file> <instance.wcnf>

(maxacdc/code/core/AcdcTrace.cc; the plan is in solver/PLAN.md, C13, step 7).
The solver only writes: the search is the same with and without the trace.

Format. A gzip stream: the magic b"ACTR\\x01", then records. u is an unsigned
integer, 7 bits at a time, the low bits first. A literal is its number,
2 * variable + 1 if negated. h is 8 bytes, little endian: the hash of the set of
literals of a clause.

    'H' u(variables)                      the number of variables; written again when it has
                                          grown (the encodings of the bound add variables)
    'A' h u(size) size * u(literal)       a clause is added to the database
    'R' h                                 one clause with this hash is removed
    'Z'                                   the end of D0: the clauses so far are
                                          those at the start of the search,
                                          after preprocessing
    'C' u(call) u(level) u(prefix) u(n) n * u(literal)
                                          a call of the first phase. The node's
                                          assignment N is the first `prefix`
                                          literals of the previous call's N,
                                          then these n
    'K' u(call) u(kind) u(used) u(assumed + 1) u(|S|) S u(|L|) L u(|E|) E
                                          a contradiction. kind 0: a group, S
                                          is its soft literals; 1: a fix, L is
                                          the clause learned; 2: a unit, L is
                                          the unit. used: the trace-back read an
                                          explanation of the constraints. E: the
                                          explanations of the iteration, each
                                          u(size) then the literals
    'T' u(n) n * u(field)                 the trailer

The database D at a 'K' record is the multiset of the 'A' records so far less
the 'R' records. A call writes the difference to the previous one just before
its first contradiction, and again inside the call if the database changed.

Usage: c13_trace.py TRACE [--stats SOLVER_OUTPUT]
Prints a summary and checks the trace for consistency (the database never loses
a clause it does not have, the assignment prefixes fit, the counts agree with the
trailer, and with the statistics line of the solver's output if one is given).
Exit code 1 if a check fails.
"""
import json
import re
import sys
import zlib
from collections import Counter

MAGIC = b"ACTR\x01"

FIELDS = ["calls", "contradictions", "used", "seen", "seen_used", "logged", "logged_used", "groups", "fixes",
          "units", "d0_clauses", "syncs", "clauses_added", "clauses_removed", "unused_sample"]


def read_bytes(path):
    """The decompressed bytes. A trace that was cut short (a run killed at its
    timeout) gives what was written."""
    with open(path, "rb") as f:
        raw = f.read()
    d = zlib.decompressobj(zlib.MAX_WBITS | 16)
    try:
        out = d.decompress(raw)
    except zlib.error:
        out = b""
    return out


def records(data):
    """Yield the records as tuples; stop at an incomplete one."""
    if data[:5] != MAGIC:
        raise ValueError("not a trace: bad magic")
    pos = 5
    n = len(data)

    def u():
        nonlocal pos
        v = 0
        shift = 0
        while True:
            b = data[pos]
            pos += 1
            v |= (b & 0x7F) << shift
            if b < 0x80:
                return v
            shift += 7

    def lits(k):
        return tuple(u() for _ in range(k))

    while pos < n:
        start = pos
        try:
            tag = chr(data[pos])
            pos += 1
            if tag == "H":
                yield ("H", u())
            elif tag == "A":
                h = int.from_bytes(data[pos:pos + 8], "little")
                if pos + 8 > n:
                    raise IndexError
                pos += 8
                size = u()
                yield ("A", h, lits(size))
            elif tag == "R":
                if pos + 8 > n:
                    raise IndexError
                h = int.from_bytes(data[pos:pos + 8], "little")
                pos += 8
                yield ("R", h)
            elif tag == "Z":
                yield ("Z",)
            elif tag == "C":
                call, level, prefix, k = u(), u(), u(), u()
                yield ("C", call, level, prefix, lits(k))
            elif tag == "K":
                call, kind, used, assumed = u(), u(), u(), u()
                s = lits(u())
                learned = lits(u())
                e = []
                for _ in range(u()):
                    e.append(lits(u()))
                yield ("K", call, kind, used, assumed - 1, s, learned, tuple(e))
            elif tag == "T":
                yield ("T", lits(u()))
            else:
                raise ValueError(f"unknown record {tag!r} at byte {start}")
        except IndexError:  # the last record is incomplete
            return


def clause_hash(lits):
    """The hash that the solver computes (AcdcTrace.cc), for the tests."""
    M = (1 << 64) - 1

    def mix(x):
        x = (x + 0x9E3779B97F4A7C15) & M
        x = ((x ^ (x >> 30)) * 0xBF58476D1CE4E5B9) & M
        x = ((x ^ (x >> 27)) * 0x94D049BB133111EB) & M
        return x ^ (x >> 31)

    h = mix(len(lits) + 0x100000000)
    for l in lits:
        h = (h + mix(l)) & M
    return h


def summarize(path, check_hashes=True):
    """Read the trace; return (summary dict, list of problems)."""
    problems = []
    data = read_bytes(path)
    db = Counter()
    d0 = None
    n_prev = 0
    calls = 0
    last_call = None
    kinds = Counter()
    kinds_used = Counter()
    logged = 0
    explanations = 0
    trailer = None
    nvars = None
    adds = removes = 0
    bad_hash = 0
    for rec in records(data):
        tag = rec[0]
        if tag == "H":
            nvars = rec[1]
        elif tag == "A":
            _, h, lits = rec
            if check_hashes and clause_hash(lits) != h:
                bad_hash += 1
            db[h] += 1
            adds += 1
        elif tag == "R":
            h = rec[1]
            if db[h] <= 0:
                problems.append(f"a clause is removed that the database does not have (hash {h:016x})")
            else:
                db[h] -= 1
            removes += 1
        elif tag == "Z":
            d0 = sum(db.values())
        elif tag == "C":
            _, call, level, prefix, new = rec
            if prefix > n_prev:
                problems.append(f"call {call}: prefix {prefix} is longer than the previous assignment ({n_prev})")
            n_prev = prefix + len(new)
            calls += 1
            last_call = call
        elif tag == "K":
            _, call, kind, used, assumed, s, learned, e = rec
            if call != last_call:
                problems.append(f"a contradiction of call {call} after call {last_call}")
            kinds[kind] += 1
            kinds_used[kind] += used
            logged += 1
            explanations += len(e)
            if kind == 0 and not s:
                problems.append(f"call {call}: a group without soft literals")
            if kind != 0 and s:
                problems.append(f"call {call}: kind {kind} with a group")
            if kind != 0 and not learned:
                problems.append(f"call {call}: kind {kind} without a learned clause")
            if nvars is not None:
                for l in s + learned + tuple(x for c in e for x in c) + ((assumed,) if assumed >= 0 else ()):
                    if l >= 2 * nvars:
                        problems.append(f"call {call}: literal {l} out of range")
                        break
        elif tag == "T":
            trailer = dict(zip(FIELDS, rec[1]))
    if nvars is None:
        problems.append("no header")
    if d0 is None:
        problems.append("no end of D0 ('Z')")
    if bad_hash:
        problems.append(f"{bad_hash} clauses whose hash differs from the one the solver wrote")
    summary = {
        "variables": nvars, "d0_clauses": d0, "database_end": sum(db.values()), "calls": calls, "logged": logged,
        "groups": kinds[0], "fixes": kinds[1], "units": kinds[2],
        "logged_used": sum(kinds_used.values()), "groups_used": kinds_used[0], "fixes_used": kinds_used[1],
        "units_used": kinds_used[2], "explanations": explanations, "clauses_added": adds, "clauses_removed": removes,
        "trailer": trailer, "bytes": len(data),
    }
    if trailer is None:
        problems.append("no trailer (the run was cut short?)")
    else:
        for key, got in [("logged", logged), ("logged_used", summary["logged_used"]), ("groups", kinds[0]),
                         ("fixes", kinds[1]), ("units", kinds[2]), ("calls", calls), ("d0_clauses", d0),
                         ("clauses_added", adds), ("clauses_removed", removes)]:
            if key == "calls":  # the trailer's `calls` is the solver's count of calls of the first phase
                continue
            if trailer[key] != got:
                problems.append(f"trailer {key} = {trailer[key]}, the records have {got}")
    return summary, problems


def solver_stats(text):
    """The `c acdc-fixed {...}` line of the solver's output, as a dict."""
    m = re.findall(r"^c acdc-fixed (\{.*\})", text, re.M)
    return json.loads(m[-1]) if m else None


def compare_stats(summary, stats):
    """The trailer against the counters of the solver."""
    problems = []
    t = summary["trailer"]
    if t is None or stats is None:
        return problems
    for tkey, skey in [("calls", "lk_calls"), ("contradictions", "lk_contras"), ("used", "lk_contras_used")]:
        if t[tkey] != stats[skey]:
            problems.append(f"trailer {tkey} = {t[tkey]}, the solver counts {stats[skey]} ({skey})")
    if t["seen"] != stats["lk_contras"]:
        problems.append(f"the trace saw {t['seen']} contradictions, the solver counts {stats['lk_contras']}")
    if t["seen_used"] != stats["lk_contras_used"]:
        problems.append(f"the trace saw {t['seen_used']} used contradictions, the solver counts {stats['lk_contras_used']}")
    if summary["calls"] > stats["lk_calls"]:
        problems.append(f"{summary['calls']} call records for {stats['lk_calls']} calls")
    return problems


def main(argv):
    args = argv[1:]
    stats_file = None
    if "--stats" in args:
        i = args.index("--stats")
        stats_file = args[i + 1]
        del args[i:i + 2]
    if len(args) != 1:
        print(__doc__)
        return 2
    summary, problems = summarize(args[0])
    if stats_file:
        with open(stats_file) as f:
            problems += compare_stats(summary, solver_stats(f.read()))
    for k, v in summary.items():
        print(f"{k}: {v}")
    if problems:
        print("PROBLEMS:")
        for p in problems[:20]:
            print("  " + p)
        if len(problems) > 20:
            print(f"  ... and {len(problems) - 20} more")
        return 1
    print("consistent")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
