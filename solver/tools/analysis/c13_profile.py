#!/usr/bin/env python3
"""C13: where does the price of the constraints in the lookahead go? (macOS). Run in solver/:

  python3 tools/analysis/c13_profile.py run [OUTDIR]     # profiled runs, one at a time
  python3 tools/analysis/c13_profile.py parts [OUTDIR]   # the table

OUTDIR defaults to results/raw/c13_profile/, which git ignores.

"run" starts the fork with -acdc-fixed (check) and with -acdc-fixed -acdc-lookahead (c13), seeds 1 and 2, on four
instances, attaches /usr/bin/sample 0.5 s after the start and samples every millisecond until the run ends (as
c11_profile.py does). "parts" attributes every sample to a part by the source line of the sampled code, so that
inlined code is counted where it is written:
- C13 mode: the functions lk* of core/Solver.cc (the counters, the three rules, the explanations, the resets);
- constraints, main search: the functions pc*;
- lookahead, MaxCDCL: lookahead, lookahead_, propagateForLK, FurtherLA.cc and the trace-back of the lookahead;
- main propagation, conflict analysis, clause database: as in c11_profile.py;
- other.
The time per conflict of a part is its share of the samples times the CPU time per conflict (MaxCDCL's "c CPU
time" and "c conflicts"). The table gives the medians over the seeds.
"""
import re
import statistics
import subprocess
import sys
import time
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from c11_profile import LINE, LOC, name_of  # noqa: E402

SOLVER = Path(__file__).resolve().parents[2]
DATA = SOLVER.parent / "data"
FORK = SOLVER / "maxacdc" / "code" / "simp" / "maxacdc"
SOURCE = SOLVER / "maxacdc" / "code" / "core" / "Solver.cc"
INSTANCES = {
    "maxcut-reg3_s5": DATA / "converted/data/generated/maxcut-reg3/maxcut-reg3_s5.mc.wcnf",
    "maxcut-reg4_s4": DATA / "converted/data/generated/maxcut-reg4/maxcut-reg4_s4.mc.wcnf",
    "p2500": DATA / "converted/data/borchers/100varprobs/2satprobs/p2500.cnf.wcnf",
    "gnp-d16_s9": DATA / "generated/gnp-d16/gnp-d16_s9.wcnf",
}
CONFIGS = {"check": ["-acdc-fixed"], "c13": ["-acdc-fixed", "-acdc-lookahead"]}
SEEDS = (1, 2)

PARTS = [
    ("C13 mode", None),
    ("constraints, main search", None),
    ("lookahead, MaxCDCL", {"lookahead", "lookahead_", "propagateForLK", "simplepropagateForLK", "lookbackResetTrail",
                            "collectAssumedLits", "simplelookback", "learnIsetClause", "setCore", "allocNewCore"}),
    ("main propagation", {"propagate", "lPropagate"}),
    ("conflict analysis", {"analyze", "analyzeSoftConflict", "litRedundant", "binResMinimize", "getAllUIP", "FindConflictLevel"}),
    ("clause database", {"reduceDB", "removeClause", "detachClause", "relocAll", "garbageCollect", "checkGarbage", "simplifyAll"}),
]
ORDER = [p for p, _ in PARTS] + ["other"]


def function_of_lines():
    """For each line of core/Solver.cc, the name of the function it is in (by the definitions at the left margin)."""
    owner = {}
    current = None
    pat = re.compile(r"^[A-Za-z_].*\bSolver::(\w+)\s*\(")
    for no, line in enumerate(SOURCE.read_text(errors="replace").splitlines(), 1):
        m = pat.match(line)
        if m:
            current = m.group(1)
        owner[no] = current
    return owner


OWNER = function_of_lines()


def attribute(frames):
    """frames: root .. leaf, each (name, file, line). The sampled line decides when it is one of ours."""
    name, file, line = frames[-1]
    if file == "Solver.cc":
        fn = OWNER.get(line) or ""
        if fn.startswith("lk") or fn.startswith("trace"):
            return "C13 mode"
        if fn.startswith("pc"):
            return "constraints, main search"
    for name, file, _ in reversed(frames):
        if name.startswith("lk") and name[2:3].isupper():
            return "C13 mode"
        if name.startswith("pc") and name[2:3].isupper():
            return "constraints, main search"
        for part, names in PARTS:
            if names and name in names:
                return part
        if file == "FurtherLA.cc":
            return "lookahead, MaxCDCL"
    return "other"


def run(out):
    out.mkdir(parents=True, exist_ok=True)
    for inst, path in INSTANCES.items():
        for config, flags in CONFIGS.items():
            for seed in SEEDS:
                name = f"{inst}__{config}__seed{seed}"
                with open(out / f"{name}.out", "w") as f:
                    proc = subprocess.Popen([str(FORK), str(path), *flags, f"-rnd-seed={seed}"], stdout=f, stderr=subprocess.STDOUT)
                    time.sleep(0.5)
                    subprocess.run(["sample", str(proc.pid), "300", "-mayDie", "-file", str(out / f"{name}.txt")],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                    proc.wait()
                print(name, "done", flush=True)


def samples_by_part(report):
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


def run_stats(out_file):
    text = out_file.read_text(errors="replace")
    cpu = re.findall(r"^c CPU time\s*: ([\d.]+)", text, re.M)
    conf = re.findall(r"^c conflicts\s*: (\d+)", text, re.M)
    return float(cpu[-1]), int(conf[-1])


def parts(out):
    for inst in INSTANCES:
        table = defaultdict(lambda: defaultdict(list))
        totals = defaultdict(list)
        for config in CONFIGS:
            for seed in SEEDS:
                name = f"{inst}__{config}__seed{seed}"
                counts = samples_by_part(out / f"{name}.txt")
                cpu, conflicts = run_stats(out / f"{name}.out")
                per_conflict = cpu / conflicts * 1e6
                total = sum(counts.values())
                if total < 200:  # a run too short to be sampled (sample attaches 0.5 s after the start)
                    print(f"{name}: only {total} samples, skipped", file=sys.stderr)
                    continue
                totals[config].append(per_conflict)
                for part in ORDER:
                    table[part][config].append(counts.get(part, 0) / total * per_conflict)
        if not totals["check"] or not totals["c13"]:
            print(f"\n{inst}: too few samples")
            continue
        a, b = statistics.median(totals["check"]), statistics.median(totals["c13"])
        print(f"\n{inst}: CPU time per conflict {a:.0f} µs check, {b:.0f} µs c13 ({100 * (b / a - 1):+.0f}%; medians over the seeds {SEEDS})\n")
        print("| part | µs per conflict, check | c13 | difference |")
        print("|---|---:|---:|---:|")
        for part in ORDER:
            x = statistics.median(table[part]["check"])
            y = statistics.median(table[part]["c13"])
            print(f"| {part} | {x:.0f} | {y:.0f} | {y - x:+.0f} |")


def main():
    cmd = sys.argv[1] if len(sys.argv) > 1 else ""
    out = Path(sys.argv[2]) if len(sys.argv) > 2 else SOLVER / "results" / "raw" / "c13_profile"
    if cmd == "run":
        run(out)
    elif cmd == "parts":
        parts(out)
    else:
        print(__doc__)


if __name__ == "__main__":
    main()
