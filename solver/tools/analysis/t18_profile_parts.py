#!/usr/bin/env python3
"""Attribute the samples of t18_profile.py's runs to the parts of the search.

  python3 tools/analysis/t18_profile_parts.py OUTDIR

The report gives, for every sample, the leaf frame and the source line of its
program counter. Inlined code keeps the line of the function it came from, so
the counter updates (State::update_terms, inlined into assign and unassign in
the normal build) are found by their lines. Times are the run's search time
split by the share of the samples, per search node.
"""
import json
import re
import sys
from collections import defaultdict
from pathlib import Path

LINE = re.compile(r"^( {4}[ +!:|]*?)(\d+) (.*)$")
LOC = re.compile(r"\s(\w+\.(?:cpp|hpp)):(\d+)$")

# Source lines (state.cpp, state.hpp) of the constraint code, as of commit
# c5e428e; they move when the code changes.
UPDATE_TERMS = range(121, 165)                # State::update_terms
FEED_CHECKS = {56, 66, 82, 90, 100, 116}     # "terms && feed_head_[c] != kNoFeed" in assign and unassign
TERM_STATE = range(172, 181)                  # state.hpp, State::term_state
PROPAGATION = set(range(166, 207)) | set(range(208, 239))  # enqueue, implied_literals, sum check
CREATION = ("Search::make_constraint", "State::add_constraint", "State::remove_last_constraint")
PROP_FUNCS = ("State::implied_literals", "State::enqueue", "State::sum_constraint", "State::add_term_weight")


def short(symbol):
    name = symbol.split("  (in ")[0].replace("accusolver::", "")
    depth = 0
    for i, ch in enumerate(name):  # cut the argument list
        if ch == "(" and depth == 0 and i > 0:
            return name[:i]
        if ch == "<":
            depth += 1
        elif ch == ">":
            depth -= 1
    return name


def leaves(path):
    """(name, file, line, self samples, ancestors) for every node with own samples."""
    lines = path.read_text().splitlines()
    start = lines.index("Call graph:") + 1
    out, stack = [], []  # stack entries: [name, loc, count, child sum, ancestors]

    def close(entry):
        own = entry[2] - entry[3]
        if own > 0:
            out.append((entry[0], *entry[1], own, entry[4]))

    for line in lines[start:]:
        m = LINE.match(line)
        if not m:
            break
        depth = (len(m.group(1)) - 4) // 2
        count, text = int(m.group(2)), m.group(3)
        loc = LOC.search(text)
        where = (loc.group(1), int(loc.group(2))) if loc else ("", 0)
        while len(stack) > depth:
            close(stack.pop())
        ancestors = (stack[-1][4] | {stack[-1][0]}) if stack else frozenset()
        if stack:
            stack[-1][3] += count
        stack.append([short(text), where, count, 0, frozenset(ancestors)])
    while stack:
        close(stack.pop())
    return out


def part(name, file, line, ancestors):
    if "Search::run" not in ancestors and name != "Search::run":
        return None
    in_ub = "Search::subset_reduction" in ancestors or name == "Search::subset_reduction"
    if name in CREATION or any(a in CREATION for a in ancestors):
        return "creating and removing C(v)"
    if name in PROP_FUNCS or (file == "state.cpp" and line in PROPAGATION):
        return "propagation and sum check"
    counters = (name == "State::update_terms" or (file == "state.cpp" and line in UPDATE_TERMS)
                or (name in ("State::assign", "State::unassign") and file == "state.cpp" and line in FEED_CHECKS)
                or (file == "state.hpp" and line in TERM_STATE))
    if counters:
        return "counter updates in the UB probes" if in_ub else "counter updates on the search path"
    return "UB, other work" if in_ub else "search, other work"


def stats(path):
    for line in path.read_text().splitlines():
        if line.startswith("c stats "):
            return json.loads(line[len("c stats "):])
    raise ValueError(f"no stats line in {path}")


PARTS = ["UB, other work", "counter updates in the UB probes", "search, other work",
         "counter updates on the search path", "creating and removing C(v)", "propagation and sum check"]
CONFIGS = ["failed", "failed-cv", "failed-full"]


def main():
    runs = Path(sys.argv[1])
    table = defaultdict(dict)
    for txt in sorted(runs.glob("*.txt")):
        inst, config, build = txt.stem.split("__")
        parts = defaultdict(int)
        for name, file, line, own, anc in leaves(txt):
            p = part(name, file, line, anc)
            if p is not None:
                parts[p] += own
        table[inst, build][config] = (parts, stats(txt.with_suffix(".out")))
    for (inst, build), by in sorted(table.items()):
        if set(by) != set(CONFIGS):
            continue
        print(f"\n## {inst}, {build} build: microseconds per node\n")
        print("| part | " + " | ".join(CONFIGS) + " |")
        print("|---|" + "---:|" * len(CONFIGS))
        for p in PARTS + ["total"]:
            cells = []
            for c in CONFIGS:
                parts, st = by[c]
                total = sum(parts.values())
                share = 1.0 if p == "total" else parts.get(p, 0) / total
                cells.append(f"{1e6 * share * st['time_search'] / st['nodes']:.1f}")
            print(f"| {p} | " + " | ".join(cells) + " |")
        print("| nodes | " + " | ".join(f"{by[c][1]['nodes']:,}" for c in CONFIGS) + " |")
        print("| search s | " + " | ".join(f"{by[c][1]['time_search']:.2f}" for c in CONFIGS) + " |")
        print("| samples | " + " | ".join(f"{sum(by[c][0].values()):,}" for c in CONFIGS) + " |")
        print("| C(v) added | " + " | ".join(f"{by[c][1]['constraints']:,}" for c in CONFIGS) + " |")


if __name__ == "__main__":
    main()
