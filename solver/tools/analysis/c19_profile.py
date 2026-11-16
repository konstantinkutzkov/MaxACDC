#!/usr/bin/env python3
"""C19: where the time goes on the progress set (macOS), MaxCDCL against a version of our solver. Run in solver/:

    python3 tools/analysis/c19_profile.py run --label NAME --binary PATH --instances KEY [KEY ...] [--seed 2]
    python3 tools/analysis/c19_profile.py parts --label NAME --instances KEY [KEY ...] [--seed 2]

KEY is a part of an instance's name in the progress set (tools/analysis/c19_progress.py). "run" starts MaxCDCL (the
fork without switches) and the version (-acdc-encode) on each instance, one run at a time, 180 s of CPU, attaches
/usr/bin/sample 0.5 s after the start and samples every millisecond until the run ends, as tools/analysis/
c11_profile.py; the reports and outputs go to results/raw/c19_profile/ (not committed). "parts" attributes each sample
to a part of the solver (walking from the sampled frame towards main(), the first frame that belongs to a part
decides) and prints the CPU seconds of each part for both solvers.
"""
import argparse
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c11_profile as C  # noqa: E402
import c19_progress as P  # noqa: E402

D = P.D
OUT = D.RES / "raw" / "c19_profile"
PARTS = [
    ("encoding", {"encInit", "encAddClause", "encInline", "encFlush", "encNewAux", "encPrint"}),
    ("simplification", {"eliminate", "eliminateVar", "buildElimHeap", "crossResolvents",
                                "simplifyOriginalClauses", "simplifyLearnt", "backwardSubsumptionCheck"}),
] + C.PARTS[1:]  # main propagation, lookahead, conflict analysis, clause database, backtracking, decisions, hardening
ORDER = [p for p, _ in PARTS] + ["other"]


def attribute(frames):
    for name, file, _ in reversed(frames):
        for part, names in PARTS:
            if name in names:
                return part
        if file == "FurtherLA.cc":
            return "lookahead"
    return "other"


C.attribute = attribute  # c11_profile.samples_by_part calls it


def file(base, ext):
    """base + ext; Path.with_suffix would cut a name with a dot (max_cut_60_500_6.asc__...)."""
    return base.parent / (base.name + ext)


def picks(keys):
    out = []
    for k in keys:
        hits = [(f, p) for f, p, _ in P.PROGRESS if k in p]
        if len(hits) != 1:
            sys.exit(f"{k}: {len(hits)} instances of the progress set match")
        out.append(hits[0])
    return out


def runs(a):
    for fam, path in picks(a.instances):
        for who, flags in (("maxcdcl", []), (a.label, ["-acdc-encode"])):
            yield path, who, flags, OUT / f"{P.name(path)}__{who}__s{a.seed}"


def do_run(a):
    OUT.mkdir(parents=True, exist_ok=True)
    P.wait_for_load(a.max_load)
    for path, who, flags, base in runs(a):
        binary = a.maxcdcl_binary if who == "maxcdcl" else a.binary
        with open(file(base, ".out"), "w") as fh:
            proc = subprocess.Popen([str(binary)] + flags + [f"-rnd-seed={a.seed}", f"-cpu-lim={P.LIMIT}",
                                    str(D.REPO / path)], stdout=fh, stderr=subprocess.STDOUT)
            time.sleep(0.5)
            subprocess.run(["sample", str(proc.pid), str(2 * P.LIMIT), "-mayDie", "-file",
                            str(file(base, ".txt"))], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            proc.wait()
        print(base.name, "done", flush=True)
    return 0


def do_parts(a):
    rows = {}
    for path, who, _, base in runs(a):
        counts = C.samples_by_part(file(base, ".txt"))
        cpu, conflicts = C.run_stats(file(base, ".out"))
        total = sum(counts.values())
        rows[(path, who)] = (cpu, conflicts, {p: counts.get(p, 0) / total * cpu for p in ORDER})
    for fam, path in picks(a.instances):
        (cm, km, m), (co, ko, o) = rows[(path, "maxcdcl")], rows[(path, a.label)]
        print(f"\n{P.name(path)} ({fam}), seed {a.seed}: MaxCDCL {cm:.1f} s, {km} conflicts; {a.label} {co:.1f} s, "
              f"{ko} conflicts\n")
        print(f"| part | MaxCDCL s | {a.label} s | difference s |")
        print("|---|---:|---:|---:|")
        for p in ORDER:
            if m[p] >= 0.05 or o[p] >= 0.05:
                print(f"| {p} | {m[p]:.1f} | {o[p]:.1f} | {o[p] - m[p]:+.1f} |")
    return 0


def own_by_function(report):
    """function -> samples of its own (the sampled frame), from a sample report's call graph."""
    lines = Path(report).read_text(errors="replace").splitlines()
    start = lines.index("Call graph:") + 1
    counts, stack = {}, []

    def close(entry):
        own = entry[1] - entry[2]
        if own > 0:
            counts[entry[0]] = counts.get(entry[0], 0) + own

    for text_line in lines[start:]:
        m = C.LINE.match(text_line)
        if not m:
            break
        depth = (len(m.group(1)) - 4) // 2
        count, text = int(m.group(2)), m.group(3)
        while len(stack) > depth:
            close(stack.pop())
        if stack:
            stack[-1][2] += count
        stack.append([C.name_of(text), count, 0])
    while stack:
        close(stack.pop())
    return counts


def single(a):
    """(name, switches, base) of each configuration of a single instance (run1, parts1)."""
    for c in a.config:
        name, flags = c.split("=", 1)
        yield name, flags.split(), OUT / f"{P.name(a.instance)}__{name}__s{a.seed}"


def do_run1(a):
    """One instance, named configurations of one binary (name= is MaxCDCL), one run at a time, sampled."""
    OUT.mkdir(parents=True, exist_ok=True)
    P.wait_for_load(a.max_load)
    for name, flags, base in single(a):
        with open(file(base, ".out"), "w") as fh:
            proc = subprocess.Popen([str(a.binary)] + flags + [f"-rnd-seed={a.seed}", f"-cpu-lim={a.limit}",
                                    str(D.REPO / a.instance)], stdout=fh, stderr=subprocess.STDOUT)
            time.sleep(0.5)
            subprocess.run(["sample", str(proc.pid), str(2 * a.limit), "-mayDie", "-file", str(file(base, ".txt"))],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            proc.wait()
        print(base.name, "done", flush=True)
    return 0


def do_parts1(a):
    cols = []
    for name, _, base in single(a):
        counts = C.samples_by_part(file(base, ".txt"))
        cpu, conflicts = C.run_stats(file(base, ".out"))
        total = sum(counts.values())
        funcs = own_by_function(file(base, ".txt"))
        ftot = sum(funcs.values())
        cols.append((name, cpu, conflicts, {p: counts.get(p, 0) / total * cpu for p in ORDER},
                     {f: s / ftot * cpu for f, s in funcs.items()}))
    print(f"\n{P.name(a.instance)}, seed {a.seed}: " + "; ".join(f"{n} {c:.1f} s, {k} conflicts"
                                                              for n, c, k, _, _ in cols) + "\n")
    print("| part | " + " | ".join(f"{n} s" for n, *_ in cols) + " |")
    print("|---|" + "---:|" * len(cols))
    for p in ORDER:
        if any(c[3][p] >= 0.05 for c in cols):
            print(f"| {p} | " + " | ".join(f"{c[3][p]:.1f}" for c in cols) + " |")
    names = sorted({f for c in cols for f in c[4]}, key=lambda f: -max(c[4].get(f, 0) for c in cols))[:a.top]
    print("\n| function (own samples) | " + " | ".join(f"{n} s" for n, *_ in cols) + " |")
    print("|---|" + "---:|" * len(cols))
    for f in names:
        print(f"| {f} | " + " | ".join(f"{c[4].get(f, 0):.1f}" for c in cols) + " |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    for cmd in ("run", "parts"):
        p = sub.add_parser(cmd)
        p.add_argument("--label", required=True)
        p.add_argument("--instances", nargs="+", required=True)
        p.add_argument("--seed", type=int, default=2)
        if cmd == "run":
            p.add_argument("--binary", required=True)
            p.add_argument("--maxcdcl-binary", default=str(D.g.DEFAULT_BINARY))
            p.add_argument("--max-load", type=float, default=4.0)
    for cmd in ("run1", "parts1"):  # C20 (16 Nov): one instance, named configurations
        p = sub.add_parser(cmd)
        p.add_argument("--instance", required=True)
        p.add_argument("--config", action="append", required=True, help="name=switches; name= is MaxCDCL")
        p.add_argument("--seed", type=int, default=1)
        if cmd == "run1":
            p.add_argument("--binary", required=True)
            p.add_argument("--limit", type=int, default=600)
            p.add_argument("--max-load", type=float, default=4.0)
        else:
            p.add_argument("--top", type=int, default=15)
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "parts": do_parts, "run1": do_run1, "parts1": do_parts1}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
