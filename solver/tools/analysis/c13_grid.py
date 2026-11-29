#!/usr/bin/env python3
"""The grid of C13, step 6: what do the constraints gain? (solver/PLAN.md, C13, design point 6)

    python3 tools/analysis/c13_grid.py run    [--seeds 30] [--jobs 4] [--csv results/c13_grid.csv] ...
    python3 tools/analysis/c13_grid.py report [--csv results/c13_grid.csv]

The measure is the instructions retired of the whole run (/usr/bin/time -l, macOS): they are deterministic for a
given seed, do not depend on the load of the machine, and include the work of the constraints. The conflicts and
the counters that explain them are recorded in every run. Running times are recorded, not compared.

Configurations (the fork, maxacdc/code/simp/maxacdc):
    plain    MaxCDCL on the original input
    check    -acdc-fixed: the constraints in the main search only
    c13      -acdc-fixed -acdc-lookahead: and in the first phase of the lookahead
    family   -acdc-fixed -acdc-clauses=1000000: every family written as permanent clauses (not for gnp-d16_s9,
             whose families hold 40.7 million clauses)
Reading: check against plain is what the main search gains; c13 against check is what the lookahead adds; c13
against plain is all of it.

The random seed is the switch -rnd-seed. The runs are resumable: a row that is in the CSV is not run again. Use a copy
of the binary for a long grid (--binary), so that a rebuild does not change it; its commit and hash are recorded.
"""
import argparse
import csv
import hashlib
import json
import os
import random
import re
import signal
import statistics
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from solver_input import original_input_flags  # noqa: E402

SOLVER_DIR = Path(__file__).resolve().parents[2]
REPO_DIR = SOLVER_DIR.parent
DEFAULT_BINARY = SOLVER_DIR / "maxacdc" / "code" / "simp" / "maxacdc"
DEFAULT_CSV = SOLVER_DIR / "results" / "c13_grid.csv"

INSTANCES = {  # the panel of C14, and gnp-d16_s9
    "maxcut-reg3_s5": "data/converted/data/generated/maxcut-reg3/maxcut-reg3_s5.mc.wcnf",
    "maxcut-reg4_s4": "data/converted/data/generated/maxcut-reg4/maxcut-reg4_s4.mc.wcnf",
    "maxcut-reg4_s7": "data/converted/data/generated/maxcut-reg4/maxcut-reg4_s7.mc.wcnf",
    "pm1s_80.1": "data/converted/data/biqmac/all/mac/rudy/pm1s_80.1.wcnf",
    "p2500": "data/converted/data/borchers/100varprobs/2satprobs/p2500.cnf.wcnf",
    "gnp-d16_s9": "data/generated/gnp-d16/gnp-d16_s9.wcnf",
}
CONFIGS = {
    "plain": [],
    "check": ["-acdc-fixed"],
    "c13": ["-acdc-fixed", "-acdc-lookahead"],
    "family": ["-acdc-fixed", "-acdc-clauses=1000000"],
}
SKIP = {("gnp-d16_s9", "family")}

COLUMNS = ["instance", "config", "seed", "status", "exit_code", "optimum", "instructions", "cycles", "rss", "real", "user",
           "conflicts", "decisions", "propagations", "ticks", "lk_ticks", "s_ticks", "lookaheads", "successful_lookaheads",
           "pc_checks", "pc_forced", "pc_conflicts", "lk_calls", "lk_contras", "lk_contras_used", "lk_ub_cuts",
           "lk_updates", "lk_checks", "lk_explained", "commit", "binary_sha"]

TIME_FIELDS = {"instructions": r"(\d+)\s+instructions retired", "cycles": r"(\d+)\s+cycles elapsed",
               "rss": r"(\d+)\s+maximum resident set size"}


def parse_run(stdout: str, stderr: str) -> dict:
    """The fields of one run from the solver's output and from /usr/bin/time -l."""
    out = {}
    for key, pat in TIME_FIELDS.items():
        m = re.search(pat, stderr)
        out[key] = int(m.group(1)) if m else ""
    m = re.search(r"^\s*([\d.]+)\s+real\s+([\d.]+)\s+user", stderr, re.M)
    out["real"], out["user"] = (float(m.group(1)), float(m.group(2))) if m else ("", "")

    def last(pat, cast=int):
        m = re.findall(pat, stdout, re.M)
        return cast(m[-1]) if m else ""

    out["conflicts"] = last(r"^c conflicts\s*:\s*(\d+)")
    out["decisions"] = last(r"^c decisions\s*:\s*(\d+)")
    out["propagations"] = last(r"^c propagations\s*:\s*(\d+)")
    out["ticks"] = last(r"^c ticks\s*:\s*(\S+)", float)
    out["lk_ticks"] = last(r"^c lk_ticks\s*:\s*(\S+)", float)
    out["s_ticks"] = last(r"^c s_ticks\s*:\s*(\S+)", float)
    out["optimum"] = last(r"^o (\d+)")
    m = re.findall(r"^c nbLK: (\d+), nbSuccLK: (\d+)", stdout, re.M)
    out["lookaheads"], out["successful_lookaheads"] = (int(m[-1][0]), int(m[-1][1])) if m else ("", "")
    out["commit"] = last(r"^c Git Commit Hash:(\w+)", str)
    status = re.findall(r"^s (.*)$", stdout, re.M)
    out["status"] = {"OPTIMUM FOUND": "ok", "UNSATISFIABLE": "unsat"}.get(status[-1].strip(), status[-1].strip()) if status else "no answer"
    j = re.findall(r"^c acdc-fixed (\{.*\})", stdout, re.M)
    stats = json.loads(j[-1]) if j else {}
    for col, key in [("pc_checks", "checks"), ("pc_forced", "forced"), ("pc_conflicts", "conflicts"), ("lk_calls", "lk_calls"),
                     ("lk_contras", "lk_contras"), ("lk_contras_used", "lk_contras_used"), ("lk_ub_cuts", "lk_ub_cuts"),
                     ("lk_updates", "lk_updates"), ("lk_checks", "lk_checks"), ("lk_explained", "lk_explained")]:
        out[col] = stats.get(key, "")
    return out


def run_one(binary, instance, config, seed, timeout):
    path = REPO_DIR / INSTANCES[instance]
    flags = original_input_flags(binary) + CONFIGS[config] if config == "plain" else CONFIGS[config]
    cmd = ["/usr/bin/time", "-l", str(binary), *flags, f"-rnd-seed={seed}", str(path)]
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, start_new_session=True)
    try:
        stdout, stderr = proc.communicate(timeout=timeout)
        row = parse_run(stdout, stderr)
        row["exit_code"] = proc.returncode
        # 13 Nov (C15): a run that prints its optimum and then aborts (for instance on the final check of the
        # solution against the DIMACS file) is not solved; an optimum counts only with the exit code 30.
        if row.get("status") == "ok" and proc.returncode != 30:
            row["status"] = f"exit{proc.returncode}"
    except subprocess.TimeoutExpired:
        os.killpg(proc.pid, signal.SIGKILL)
        proc.communicate()
        row = {k: "" for k in COLUMNS}
        row["status"], row["exit_code"] = "timeout", ""
    row.update(instance=instance, config=config, seed=seed)
    return row


def read_rows(path):
    if not Path(path).exists():
        return []
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def do_run(a):
    binary = Path(a.binary)
    sha = hashlib.sha256(binary.read_bytes()).hexdigest()[:12]
    done = {(r["instance"], r["config"], int(r["seed"])) for r in read_rows(a.csv)}
    jobs = [(i, c, s) for s in range(a.seed_start, a.seed_start + a.seeds) for i in a.instances for c in a.configs
            if (i, c) not in SKIP and (i, c, s) not in done]
    print(f"{len(jobs)} runs to do ({len(done)} are in {a.csv}); binary {binary} sha {sha}", flush=True)
    if a.dry_run:
        return 0
    Path(a.csv).parent.mkdir(parents=True, exist_ok=True)
    lock = threading.Lock()
    new_file = not Path(a.csv).exists()
    f = open(a.csv, "a", newline="")
    w = csv.DictWriter(f, fieldnames=COLUMNS, extrasaction="ignore")
    if new_file:
        w.writeheader()
    counter = [0]
    t0 = time.time()

    def work(job):
        i, c, s = job
        row = run_one(binary, i, c, s, a.timeout)
        row["binary_sha"] = sha
        with lock:
            w.writerow(row)
            f.flush()
            counter[0] += 1
            if counter[0] % 20 == 0 or row["status"] not in ("ok", "unsat"):
                print(f"  {counter[0]}/{len(jobs)} done, {time.time() - t0:.0f} s; last: {i} {c} seed {s}: {row['status']}", flush=True)

    with ThreadPoolExecutor(max_workers=a.jobs) as pool:
        list(pool.map(work, jobs))
    f.close()
    print(f"finished {len(jobs)} runs in {time.time() - t0:.0f} s", flush=True)
    return 0


# ---- the report -------------------------------------------------------------------------------------------------

def quartiles(v):
    s = sorted(v)
    n = len(s)
    return s[n // 4], s[(3 * n) // 4]


def ratio_ci(a, b, rng, n_boot=4000):
    """The ratio of the medians of a and b, with a 95% bootstrap interval."""
    r = statistics.median(a) / statistics.median(b)
    boots = []
    for _ in range(n_boot):
        ra = [rng.choice(a) for _ in a]
        rb = [rng.choice(b) for _ in b]
        mb = statistics.median(rb)
        if mb:
            boots.append(statistics.median(ra) / mb)
    boots.sort()
    return r, boots[int(0.025 * len(boots))], boots[int(0.975 * len(boots)) - 1]


def collect(rows, measure):
    data = {}
    for r in rows:
        if r["status"] not in ("ok",) or r[measure] == "":
            continue
        data.setdefault((r["instance"], r["config"]), []).append(float(r[measure]))
    return data


def fmt_ratio(r, lo, hi):
    star = "" if lo <= 1 <= hi else " *"
    return f"{r:.2f} [{lo:.2f}, {hi:.2f}]{star}"


def table(rows, measure, unit, scale, rng):
    data = collect(rows, measure)
    insts = [i for i in INSTANCES if any((i, c) in data for c in CONFIGS)]
    print(f"| instance | n | plain | check | c13 | family | check / plain | c13 / check | c13 / plain |")
    print("|---|---:|---:|---:|---:|---:|---|---|---|")
    ratios = {"check / plain": [], "c13 / check": [], "c13 / plain": []}
    for i in insts:
        med = {c: (statistics.median(data[(i, c)]) / scale if (i, c) in data else None) for c in CONFIGS}
        n = min((len(data[(i, c)]) for c in ("plain", "check", "c13") if (i, c) in data), default=0)
        cells = []
        for num, den, key in (("check", "plain", "check / plain"), ("c13", "check", "c13 / check"), ("c13", "plain", "c13 / plain")):
            if (i, num) in data and (i, den) in data:
                r, lo, hi = ratio_ci(data[(i, num)], data[(i, den)], rng)
                cells.append(fmt_ratio(r, lo, hi))
                ratios[key].append(r)
            else:
                cells.append("")
        row = " | ".join("" if med[c] is None else f"{med[c]:,.2f}" for c in CONFIGS)
        print(f"| {i} | {n} | {row} | " + " | ".join(cells) + " |")
    geo = {k: (statistics.geometric_mean(v) if v else None) for k, v in ratios.items()}
    print(f"\nMedians in {unit}. Ratios of medians, with a 95% bootstrap interval; * means that it excludes 1. "
          "Geometric mean over the instances: " + ", ".join(f"{k} {g:.2f}" for k, g in geo.items() if g))


def do_report(a):
    rows = read_rows(a.csv)
    rng = random.Random(1)
    n_ok = sum(1 for r in rows if r["status"] == "ok")
    print(f"{len(rows)} runs in {a.csv}, {n_ok} solved; seeds per instance and configuration: "
          f"{sorted({int(r['seed']) for r in rows})[:1]}..{sorted({int(r['seed']) for r in rows})[-1:]}\n")
    bad = [r for r in rows if r["status"] != "ok"]
    if bad:
        print("not solved:", collections_count(bad), "\n")
    print("Instructions retired (billions)\n")
    table(rows, "instructions", "billions of instructions", 1e9, rng)
    print("\nConflicts (thousands)\n")
    table(rows, "conflicts", "thousands of conflicts", 1e3, rng)
    # the lookahead: UB-cuts per call, and instructions per conflict
    print("\nUB-cuts per lookahead call (successful lookaheads over lookaheads, median)\n")
    print("| instance | plain | check | c13 |\n|---|---:|---:|---:|")
    for i in INSTANCES:
        cells = []
        for c in ("plain", "check", "c13"):
            v = [int(r["successful_lookaheads"]) / int(r["lookaheads"]) for r in rows
                 if r["instance"] == i and r["config"] == c and r["status"] == "ok" and r["lookaheads"] not in ("", "0")]
            cells.append(f"{statistics.median(v):.2f}" if v else "")
        print(f"| {i} | " + " | ".join(cells) + " |")
    return 0


def collections_count(rows):
    out = {}
    for r in rows:
        k = (r["instance"], r["config"], r["status"])
        out[k] = out.get(k, 0) + 1
    return out


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run")
    r.add_argument("--seeds", type=int, default=30)
    r.add_argument("--seed-start", type=int, default=1)
    r.add_argument("--jobs", type=int, default=4)
    r.add_argument("--timeout", type=float, default=1800)
    r.add_argument("--csv", default=str(DEFAULT_CSV))
    r.add_argument("--binary", default=str(DEFAULT_BINARY))
    r.add_argument("--instances", nargs="+", default=list(INSTANCES), choices=list(INSTANCES))
    r.add_argument("--configs", nargs="+", default=list(CONFIGS), choices=list(CONFIGS))
    r.add_argument("--dry-run", action="store_true")
    p = sub.add_parser("report")
    p.add_argument("--csv", default=str(DEFAULT_CSV))
    a = ap.parse_args(argv[1:])
    return do_run(a) if a.cmd == "run" else do_report(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
