#!/usr/bin/env python3
"""Run exact vertex-cover preprocessing on modern conflict-graph WCNF inputs.

Each variable must have exactly one unit-weight soft unit (its preferred literal).
Every hard clause must forbid the preferred literals of two distinct variables.
The objective is the number of excluded vertices in an independent set.

Run from the repository root, e.g.:
    python3 -I solver/tools/analysis/railway_vertex_cover.py INPUT.wcnf.xz --out /tmp/new-run
Use --mode ordinary for the usual MaxACDC encoder, --seed 1 for an explicit seed,
or --kernel-only to write the reduced WCNF and reconstruction data without search.
The new output directory contains kernel.wcnf, kernel-index.json (position 1 first),
reduction.json (steps in forward order), summary.json and, on a completed solve,
original-model.txt. solver.log records the external solve when one is needed.
"""
import argparse
from collections import Counter
import gzip
import json
import lzma
import os
from pathlib import Path
import re
import signal
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from c53_fix import config_flags


def read_input(path):
    """Read signed clauses once. Keep the original hard pairs for the final model check."""
    opener = {".gz": gzip.open, ".xz": lzma.open}.get(path.suffix, open)
    preferred = {}
    hard = []
    with opener(path, "rt") as source:
        for lineno, line in enumerate(source, 1):
            fields = line.split()
            if not fields or fields[0].startswith("c"):
                continue
            if fields[-1] != "0":
                raise ValueError(f"line {lineno}: expected a terminated WCNF clause")
            if fields[0] == "h" and len(fields) == 4:
                a, b = map(int, fields[1:3])
                if not a or not b or abs(a) == abs(b):
                    raise ValueError(f"line {lineno}: expected two distinct variables")
                hard.append((a, b))
            elif fields[0] == "1" and len(fields) == 3:
                literal = int(fields[1])
                if not literal or abs(literal) in preferred:
                    raise ValueError(f"line {lineno}: missing or duplicate soft variable")
                preferred[abs(literal)] = literal
            else:
                raise ValueError(f"line {lineno}: expected a modern hard pair or a weight-one soft unit")
    graph = {v: set() for v in preferred}
    for a, b in hard:
        u, v = abs(a), abs(b)
        if preferred.get(u) != -a or preferred.get(v) != -b:
            raise ValueError(f"hard pair ({a}, {b}) does not forbid both preferred literals")
        graph[u].add(v)
        graph[v].add(u)
    return preferred, hard, graph


def remove_vertex(graph, v):
    for neighbor in graph.pop(v):
        graph[neighbor].remove(v)


def reduce_graph(graph):
    """Consume the adjacency sets. Return steps and the additive independence-number offset."""
    steps = []
    offset = 0
    fresh = max(graph, default=0) + 1
    while True:
        before = len(graph)
        for v in sorted(graph, key=lambda u: (len(graph[u]), u)):
            if v not in graph:
                continue
            neighbors = graph[v]
            if all(neighbors - {u} <= graph[u] for u in neighbors):
                # A maximum independent set can exchange its one neighbor of v for v.
                ordered = sorted(neighbors)
                steps.append(("simplicial", v, ordered))
                for u in [v, *ordered]:
                    remove_vertex(graph, u)
                offset += 1
            else:
                for w in sorted(neighbors, key=lambda u: (-len(graph[u]), u)):
                    if neighbors - {w} <= graph[w]:
                        # N[v] is contained in N[w]; selecting v can replace selecting w.
                        steps.append(("domination", w, v))
                        remove_vertex(graph, w)
                        break
        if len(graph) < before:
            continue
        for v in sorted(graph):
            if v not in graph or len(graph[v]) != 2:
                continue
            a, b = sorted(graph[v])
            if b in graph[a]:
                continue
            # A selected new vertex represents both endpoints; an unselected one represents v.
            neighbors = (graph[a] | graph[b]) - {v, a, b}
            for u in (v, a, b):
                remove_vertex(graph, u)
            graph[fresh] = neighbors
            for u in neighbors:
                graph[u].add(fresh)
            steps.append(("fold", fresh, v, a, b))
            offset += 1
            fresh += 1
        if len(graph) == before:
            return steps, offset


def write_json(path, value):
    path.write_text(json.dumps(value, separators=(",", ":")) + "\n")


def write_kernel(directory, graph, steps):
    vertex_ids = sorted(graph)
    index = {v: i for i, v in enumerate(vertex_ids, 1)}
    with (directory / "kernel.wcnf").open("w") as out:
        for u in vertex_ids:
            for v in sorted(graph[u]):
                if u < v:
                    print("h", -index[u], -index[v], 0, file=out)
        for v in vertex_ids:
            print(1, index[v], 0, file=out)
    write_json(directory / "kernel-index.json", vertex_ids)
    write_json(directory / "reduction.json", steps)
    return vertex_ids


def lift(selected, steps):
    """Reverse the reductions on a set of kernel vertices satisfying their soft preferences."""
    selected = set(selected)
    for op, *args in reversed(steps):
        if op == "simplicial":
            selected.add(args[0])
        elif op == "fold":
            w, v, a, b = args
            if w in selected:
                selected.remove(w)
                selected.update((a, b))
            else:
                selected.add(v)
    return selected


def returned_set(log, ids, graph):
    costs = re.findall(r"^o (\d+)\s*$", log, re.M)
    parts = re.findall(r"^v[ \t]+([^\n]*)", log, re.M)
    if not parts or not costs:
        raise ValueError("solver optimum message lacks an objective or model")
    bits = "".join(s.strip() for s in parts)
    if len(bits) == len(ids) and set(bits) <= {"0", "1"}:
        selected = {v for v, bit in zip(ids, bits) if bit == "1"}
    else:
        literals = [n for n in map(int, " ".join(parts).split()) if n]
        if sorted(abs(n) for n in literals) != list(range(1, len(ids) + 1)):
            raise ValueError("incomplete or invalid kernel model")
        selected = {ids[n - 1] for n in literals if n > 0}
    cost = int(costs[-1])
    if len(ids) - len(selected) != cost or any(graph[u] & selected for u in selected):
        raise ValueError("returned assignment fails the kernel WCNF or reported objective")
    return cost, selected


def check_and_write_model(directory, preferred, hard, selected, cost):
    if selected - preferred.keys():
        raise ValueError("lifted assignment references a non-input variable")
    true_vars = {v for v, p in preferred.items() if (v in selected) == (p > 0)}
    def satisfied(lit):
        return (abs(lit) in true_vars) == (lit > 0)
    if any(not (satisfied(a) or satisfied(b)) for a, b in hard):
        raise ValueError("lifted assignment violates an original hard clause")
    if sum(not satisfied(p) for p in preferred.values()) != cost:
        raise ValueError("lifted assignment has the wrong original objective")
    with (directory / "original-model.txt").open("w") as f:
        print("o", cost, file=f)
        print("s OPTIMUM FOUND", file=f)
        literals = (str(v if v in true_vars else -v) for v in sorted(preferred))
        print("v", " ".join(literals), "0", file=f)


def external_solve(args):
    flags = config_flags(args.solver.resolve(), "current" if args.mode == "ordinary" else "base")
    if args.seed is not None:
        flags.append(f"-rnd-seed={args.seed}")
    flags.append(f"-cpu-lim={args.cpu}")
    cmd = [str(args.solver.resolve()), *flags, str((args.out / "kernel.wcnf").resolve())]
    log_path = args.out / "solver.log"
    with log_path.open("wb") as log:
        child = subprocess.Popen(cmd, stdout=log, stderr=subprocess.STDOUT)
        _, status, usage = os.wait4(child.pid, 0)
        child.returncode = os.waitstatus_to_exitcode(status)
    text = log_path.read_text(errors="replace")
    if child.returncode == 30 and re.search(r"^s OPTIMUM FOUND\s*$", text, re.M):
        status = "optimum"
    elif child.returncode == -signal.SIGXCPU or "INDETERMINATE" in text or "INTERRUPTED" in text:
        status = "incomplete"
    else:
        raise ValueError(f"unexpected solver exit {child.returncode}; see {log_path}")
    return dict(command=cmd, solver_status=status, exit_code=child.returncode,
                solve_user_cpu_s=usage.ru_utime, solve_system_cpu_s=usage.ru_stime), text


def run(args):
    start_wall, start_cpu = time.monotonic(), time.process_time()
    preferred, hard, graph = read_input(args.input)
    now = time.monotonic()
    r = dict(input=str(args.input.resolve()), mode=args.mode, seed=args.seed, cpu_limit_s=args.cpu,
             original_variables=len(graph), original_hard_clauses=len(hard),
             distinct_edges=sum(map(len, graph.values())) // 2, read_wall_s=now - start_wall)
    args.out.mkdir(parents=True, exist_ok=False)
    steps, offset = reduce_graph(graph)
    then = time.monotonic()
    cover_offset = len(preferred) - len(graph) - offset
    r.update(kernel_variables=len(graph), kernel_edges=sum(map(len, graph.values())) // 2,
             cover_offset=cover_offset, reduction_steps=dict(Counter(s[0] for s in steps)),
             reduce_wall_s=then - now)
    ids = write_kernel(args.out, graph, steps)
    now = time.monotonic()
    r.update(write_wall_s=now - then, status="kernel-ready", solve_wall_s=0.0,
             solve_user_cpu_s=0.0, solve_system_cpu_s=0.0, lift_and_check_wall_s=0.0)
    if not args.kernel_only:
        if ids:
            info, output = external_solve(args)
            r.update(info, solve_wall_s=time.monotonic() - now, status=info["solver_status"])
        else:
            r["status"] = "optimum"
        if r["status"] == "optimum":
            now = time.monotonic()
            kernel_cost, selected = returned_set(output, ids, graph) if ids else (0, set())
            original_cost = cover_offset + kernel_cost
            check_and_write_model(args.out, preferred, hard, lift(selected, steps), original_cost)
            r.update(kernel_optimum=kernel_cost, original_optimum=original_cost, verified_original=True,
                     lift_and_check_wall_s=time.monotonic() - now)
    r.update(driver_cpu_s=time.process_time() - start_cpu, total_wall_s=time.monotonic() - start_wall)
    write_json(args.out / "summary.json", r)
    return r


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("input", type=Path, help="modern WCNF, optionally .xz or .gz")
    p.add_argument("--out", type=Path, required=True, help="new output directory")
    p.add_argument("--kernel-only", action="store_true")
    p.add_argument("--mode", choices=("plain", "ordinary"), default="plain")
    p.add_argument("--solver", type=Path, default=HERE.parents[1] / "maxacdc/code/simp/maxacdc_release")
    p.add_argument("--cpu", type=int, default=3600, help="solver CPU limit in seconds")
    p.add_argument("--seed", type=int, help="omit to use the solver default")
    args = p.parse_args()
    if args.cpu <= 0:
        p.error("--cpu must be positive")
    if args.seed is not None and args.seed <= 0:
        p.error("--seed must be positive")
    try:
        r = run(args)
    except (ValueError, OSError) as e:
        p.exit(2, f"{e}\n")
    print(json.dumps(r, indent=2))
    return int(r["status"] == "incomplete")


if __name__ == "__main__":
    raise SystemExit(main())
