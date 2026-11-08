#!/usr/bin/env python3
"""C11, step 1: where the time per conflict goes (macOS). Run in solver/:

  python3 tools/analysis/c11_profile.py run [OUTDIR]     # 18 profiled runs, one at a time
  python3 tools/analysis/c11_profile.py parts [OUTDIR]   # the table

OUTDIR defaults to results/raw/c11_profile/, which git ignores.

"run" starts the fork without and with -acdc-fixed, with the seeds 1-3, on the
three instances below, attaches /usr/bin/sample 0.5 s after the start
(attaching during dyld stalls the process, as found in T18) and samples every
millisecond until the run ends. It writes NAME.txt (the sample report) and
NAME.out (the fork's output). The fork's normal build (make -C
maxacdc/code/simp) has -O3 and debug information.

"parts" attributes every sample to a part of the search: walking from the
sampled frame towards main(), the first frame that belongs to a part decides.
The parts:
- constraints: the MaxACDC functions (pcCheck, pcPropagateLit, pcAddClause,
  and the other pc* functions, also when their code is the sampled line);
- main propagation: propagate() and lPropagate(), on the search's trail;
- lookahead: MaxCDCL's bound computation (lookahead, lookahead_, its own
  propagation and the code of FurtherLA.cc);
- conflict analysis: analyze() and the clause minimization;
- clause database: reduceDB, removing, detaching and relocating clauses;
- backtracking: cancelUntil and cancelUntilBeginning;
- decisions: pickBranchLit;
- hardening: hardenFromQuasiSoftConflict;
- other: everything else (parsing, simplification, the search loop itself).
The time per conflict of a part is its share of the samples times the run's
CPU time per conflict (MaxCDCL's "c CPU time" and "c conflicts"). The table
gives the medians over the seeds, without and with the constraints.
"""

import re
import statistics
import subprocess
import sys
import time
from collections import defaultdict
from pathlib import Path

SOLVER = Path(__file__).resolve().parents[2]
DATA = SOLVER.parent / "data"
FORK = SOLVER / "maxacdc" / "code" / "simp" / "maxacdc"
INSTANCES = {
    "gnp-d16_s9": DATA / "generated/gnp-d16/gnp-d16_s9.wcnf",
    "pm1s_80.1": DATA / "converted/data/biqmac/all/mac/rudy/pm1s_80.1.wcnf",
    "maxcut-reg4_s4": DATA / "converted/data/generated/maxcut-reg4/maxcut-reg4_s4.mc.wcnf",
}
CONFIGS = {"without": [], "with": ["-acdc-fixed"]}
SEEDS = (1, 2, 3)

PARTS = [
    ("constraints", {"pcCheck", "pcPropagateLit", "pcAddClause", "pcGone", "pcInit", "pcPrint"}),
    ("main propagation", {"propagate", "lPropagate"}),
    ("lookahead", {"lookahead", "lookahead_", "propagateForLK", "simplepropagateForLK"}),
    ("conflict analysis", {"analyze", "litRedundant", "binResMinimize", "getAllUIP", "FindConflictLevel"}),
    ("clause database", {"reduceDB", "removeClause", "detachClause", "relocAll", "garbageCollect",
                         "checkGarbage", "simplifyAll"}),
    ("backtracking", {"cancelUntil", "cancelUntilBeginning"}),
    ("decisions", {"pickBranchLit"}),
    ("hardening", {"hardenFromQuasiSoftConflict"}),
]
ORDER = [p for p, _ in PARTS] + ["other"]
PC_LINES = range(9435, 9668)  # core/Solver.cc: pcInit .. pcPrint, as of commit 93d76df

LINE = re.compile(r"^( {4}[ +!:|]*?)(\d+) (.*)$")
LOC = re.compile(r"\s(\w+\.(?:cc|h|cpp|hpp)):(\d+)\s*$")


def name_of(text: str) -> str:
    """'Minisat::Solver::propagate()  (in maxacdc) + 4 ...' -> 'propagate'."""
    name = text.split("  (in ")[0]
    depth = 0
    for i, ch in enumerate(name):  # cut the argument list
        if ch == "(" and depth == 0 and i > 0:
            name = name[:i]
            break
        if ch == "<":
            depth += 1
        elif ch == ">":
            depth -= 1
    return name.split("::")[-1]


def run(out: Path) -> None:
    out.mkdir(parents=True, exist_ok=True)
    for inst, path in INSTANCES.items():
        for config, flags in CONFIGS.items():
            for seed in SEEDS:
                name = f"{inst}__{config}__seed{seed}"
                with open(out / f"{name}.out", "w") as f:
                    proc = subprocess.Popen([str(FORK), str(path), *flags, f"-rnd-seed={seed}"],
                                            stdout=f, stderr=subprocess.STDOUT)
                    time.sleep(0.5)
                    subprocess.run(["sample", str(proc.pid), "300", "-mayDie", "-file", str(out / f"{name}.txt")],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                    proc.wait()
                print(name, "done", flush=True)


def samples_by_part(report: Path) -> dict:
    lines = report.read_text(errors="replace").splitlines()
    start = lines.index("Call graph:") + 1
    counts = defaultdict(int)
    stack = []  # [name, file, line, count, children]

    def close(entry):
        own = entry[3] - entry[4]
        if own <= 0:
            return
        frames = [(e[0], e[1], e[2]) for e in stack] + [(entry[0], entry[1], entry[2])]
        counts[attribute(frames)] += own

    for text_line in lines[start:]:
        m = LINE.match(text_line)
        if not m:
            break
        depth = (len(m.group(1)) - 4) // 2
        count, text = int(m.group(2)), m.group(3)
        loc = LOC.search(text)
        while len(stack) > depth:
            close(stack.pop())
        if stack:
            stack[-1][4] += count
        stack.append([name_of(text), loc.group(1) if loc else "", int(loc.group(2)) if loc else 0, count, 0])
    while stack:
        close(stack.pop())
    return counts


def attribute(frames: list) -> str:
    """frames: root .. leaf, each (name, file, line)."""
    leaf = frames[-1]
    if leaf[1] == "Solver.cc" and leaf[2] in PC_LINES:
        return "constraints"
    for name, file, _ in reversed(frames):
        for part, names in PARTS:
            if name in names:
                return part
        if file == "FurtherLA.cc":
            return "lookahead"
    return "other"


def run_stats(out_file: Path):
    text = out_file.read_text(errors="replace")
    cpu = re.findall(r"^c CPU time\s*: ([\d.]+)", text, re.M)
    conf = re.findall(r"^c conflicts\s*: (\d+)", text, re.M)
    return float(cpu[-1]), int(conf[-1])


def parts(out: Path) -> None:
    table = defaultdict(lambda: defaultdict(list))  # (inst, part) -> config -> [us per conflict]
    totals = defaultdict(lambda: defaultdict(list))
    for inst in INSTANCES:
        for config in CONFIGS:
            for seed in SEEDS:
                name = f"{inst}__{config}__seed{seed}"
                counts = samples_by_part(out / f"{name}.txt")
                cpu, conflicts = run_stats(out / f"{name}.out")
                per_conflict = cpu / conflicts * 1e6
                total = sum(counts.values())
                totals[inst][config].append(per_conflict)
                for part in ORDER:
                    table[(inst, part)][config].append(counts.get(part, 0) / total * per_conflict)
    for inst in INSTANCES:
        t = totals[inst]
        print(f"\n{inst}: CPU time per conflict {statistics.median(t['without']):.0f} µs without, "
              f"{statistics.median(t['with']):.0f} µs with (medians over the seeds {SEEDS})\n")
        print("| part | µs per conflict, without | with | difference |")
        print("|---|---:|---:|---:|")
        for part in ORDER:
            a = statistics.median(table[(inst, part)]["without"])
            b = statistics.median(table[(inst, part)]["with"])
            print(f"| {part} | {a:.0f} | {b:.0f} | {b - a:+.0f} |")


def lookahead_lines(report: Path) -> dict:
    """(function, file:line) of the sampled frame -> samples, for the samples in the lookahead."""
    lines = report.read_text(errors="replace").splitlines()
    start = lines.index("Call graph:") + 1
    counts, total = defaultdict(int), 0
    stack = []

    def close(entry):
        nonlocal total
        own = entry[3] - entry[4]
        if own <= 0:
            return
        total += own
        frames = [(e[0], e[1], e[2]) for e in stack] + [(entry[0], entry[1], entry[2])]
        if attribute(frames) == "lookahead":
            counts[(entry[0], f"{entry[1]}:{entry[2]}")] += own

    for text_line in lines[start:]:
        m = LINE.match(text_line)
        if not m:
            break
        depth = (len(m.group(1)) - 4) // 2
        count, text = int(m.group(2)), m.group(3)
        loc = LOC.search(text)
        while len(stack) > depth:
            close(stack.pop())
        if stack:
            stack[-1][4] += count
        stack.append([name_of(text), loc.group(1) if loc else "", int(loc.group(2)) if loc else 0, count, 0])
    while stack:
        close(stack.pop())
    return {k: v / total for k, v in counts.items()}


def lines_table(out: Path, top: int = 15) -> None:
    """Per instance, the lookahead's lines whose time per conflict grows most with the constraints."""
    for inst in INSTANCES:
        per = defaultdict(lambda: defaultdict(list))
        for config in CONFIGS:
            for seed in SEEDS:
                name = f"{inst}__{config}__seed{seed}"
                cpu, conflicts = run_stats(out / f"{name}.out")
                us = cpu / conflicts * 1e6
                shares = lookahead_lines(out / f"{name}.txt")
                for key in set(shares) | set(per):
                    per[key][config].append(shares.get(key, 0.0) * us)
        rows = []
        for key, v in per.items():
            a = statistics.median(v["without"] + [0.0] * (len(SEEDS) - len(v["without"])))
            b = statistics.median(v["with"] + [0.0] * (len(SEEDS) - len(v["with"])))
            rows.append((b - a, a, b, key))
        rows.sort(reverse=True)
        print(f"\n{inst}: the lookahead's lines with the largest growth (µs per conflict, medians over the seeds)\n")
        print("| function | line | without | with | difference |")
        print("|---|---|---:|---:|---:|")
        for d, a, b, (func, where) in rows[:top]:
            print(f"| {func} | {where} | {a:.1f} | {b:.1f} | {d:+.1f} |")


def main() -> None:
    if len(sys.argv) < 2 or sys.argv[1] not in ("run", "parts", "lines"):
        sys.exit(__doc__)
    out = Path(sys.argv[2]) if len(sys.argv) > 2 else SOLVER / "results" / "raw" / "c11_profile"
    {"run": run, "parts": parts, "lines": lines_table}[sys.argv[1]](out)


if __name__ == "__main__":
    main()
