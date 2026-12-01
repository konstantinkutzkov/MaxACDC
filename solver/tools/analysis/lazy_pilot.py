#!/usr/bin/env python3
"""1-seed paired pilot comparing plain, eager, lazy, and lazy-after-incumbent MaxACDC.

Usage (from repository root):
  /opt/homebrew/bin/python3 -I solver/tools/analysis/lazy_pilot.py run
  /opt/homebrew/bin/python3 -I solver/tools/analysis/lazy_pilot.py report
"""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import csv
from datetime import datetime
import hashlib
import json
import lzma
import math
from pathlib import Path
import re
import shutil
import subprocess
import sys
import threading

ROOT = Path(__file__).resolve().parents[3]
BINARY_SRC = ROOT / "solver/maxacdc/code/simp/maxacdc_release"
RAW_DIR = ROOT / "solver/results/raw/lazy_pilot_01"
CSV_PATH = ROOT / "solver/results/lazy_pilot_01.csv"

CPU_LIMIT = 300
WALL_TIMEOUT = 360
JOBS = 6

ARMS: list[tuple[str, list[str]]] = [
    ("plain", ["-no-acdc-low-degree"]),
    (
        "eager",
        [
            "-no-acdc-low-degree",
            "-acdc-encode",
            "-acdc-max-delay=5",
            "-acdc-budget=2",
            "-acdc-order-delay",
            "-acdc-order-degree=-1",
            "-acdc-gate-hard-only",
            "-acdc-nonstrict",
            "-acdc-nonstrict-budget=2",
        ],
    ),
    ("lazy", ["-no-acdc-low-degree", "-acdc-encode", "-acdc-lazy", "-acdc-nonstrict"]),
    (
        "lazy_after",
        [
            "-no-acdc-low-degree",
            "-acdc-encode",
            "-acdc-lazy",
            "-acdc-nonstrict",
            "-acdc-lazy-after-incumbent",
        ],
    ),
]

# Ordered roughly longest-first for clean parallel load balancing across 6 jobs.
INSTANCES: list[tuple[str, str, str, str]] = [
    ("4_mixed_loss", "minimizing-pentagons", "minimizing-pentagons_6bafa65add", "data/mse/collection/files/6bafa65addb12024fbe9cfa24d0a60b9.wcnf.xz"),
    ("1_count_gain", "HanLin", "spinglass5_3", "data/converted/data/mse/maxcut/maxsat_instances/master_set/unweighted/maxcut/spinGlass/HanLin/spinglass5_3.pm3.wcnf.wcnf"),
    ("3_app_gain", "security-weakness-witnesses", "sww_33c1ed92", "data/mse/collection/files/33c1ed923a7ae58789a6fb75e1f0f72e.wcnf.xz"),
    ("4_mixed_loss", "tpr", "tpr_2b0032a646", "data/mse/collection/files/2b0032a6464cb7e491970883dd0cfce1.wcnf.xz"),
    ("2_allsoft_loss", "pm1s", "pm1s_100.0", "data/converted/data/biqmac/all/mac/rudy/pm1s_100.0.wcnf"),
    ("1_count_gain", "HanLin", "spinglass5_7", "data/converted/data/mse/maxcut/maxsat_instances/master_set/unweighted/maxcut/spinGlass/HanLin/spinglass5_7.pm3.wcnf.wcnf"),
    ("3_app_gain", "circuit-debugging", "circuit_a2bc02ec50", "data/mse/collection/files/a2bc02ec50e92e85b7218f2afe7fd2b7.wcnf.xz"),
    ("2_allsoft_loss", "SeanSafarpour", "SeanSafarpour_698a47fe76", "data/mse/collection/files/698a47fe7680ed7339250a7ae77be5f6.wcnf.xz"),
    ("3_app_gain", "rbac-maintenance", "rbac_96d20fa0", "data/mse/collection/files/96d20fa07eb997b0ee928b38d456a69f.wcnf.xz"),
    ("2_allsoft_loss", "pm1s", "pm1s_100.2", "data/converted/data/biqmac/all/mac/rudy/pm1s_100.2.wcnf"),
    ("4_mixed_loss", "causal-discovery", "causal_48847b2921", "data/mse/collection/files/48847b2921d1ebcb6e82ed3aa56b22c9.wcnf.xz"),
    ("1_count_gain", "max-cut", "maxcut_116eca7dc4", "data/mse/collection/files/116eca7dc4f0609074a7debd508ba94a.wcnf.xz"),
]

FIELDS = [
    "stratum", "family", "name", "file", "arm", "binary_sha", "cpu_limit",
    "status", "exit_code", "optimum", "best_o", "model_ok",
    "user", "real", "instructions", "rss_bytes",
    "conflicts", "decisions", "propagations",
    "lazy_cons", "lazy_strict", "lazy_nonstrict", "lazy_units",
    "lazy_h_clauses", "lazy_s_clauses", "lazy_open_nodes", "lazy_checks",
    "lazy_evals", "lazy_conflicts", "lazy_ns_conflicts", "lazy_unit_conflicts",
    "lazy_level0_unsat", "lazy_lit_sum", "lazy_rebuilds",
    "lazy_init_cpu", "lazy_rebuild_cpu",
    "enc_clauses", "enc_aux", "enc_time",
    "started", "ended",
]


def sha12(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()[:12]


def prepare_input(rel_path: str, name: str, input_dir: Path) -> Path:
    src = ROOT / rel_path
    if not rel_path.endswith(".xz"):
        return src
    dst = input_dir / f"{name}.wcnf"
    if not dst.exists():
        tmp = input_dir / f".{name}.wcnf.tmp"
        with lzma.open(src, "rb") as fin, tmp.open("wb") as fout:
            shutil.copyfileobj(fin, fout, length=1 << 20)
        tmp.replace(dst)
    return dst


def verify_model(wcnf_path: Path, model_bits: str, reported_cost: int) -> tuple[bool, str]:
    """Streaming exact check of a 0/1 model string against an unweighted WCNF/CNF file."""
    n_bits = len(model_bits)
    vals = bytearray(n_bits + 1)
    for i, ch in enumerate(model_bits, 1):
        if ch == "1":
            vals[i] = 1
        elif ch != "0":
            return False, f"bad char {ch!r} in v line"

    kind = None
    top = 0
    cost = 0
    in_clause = False
    is_hard = False
    clause_sat = False
    with wcnf_path.open("rb") as f:
        for line in f:
            toks = line.split()
            if not toks or toks[0].startswith(b"c"):
                continue
            if toks[0] == b"p":
                kind = toks[1]
                if kind == b"wcnf" and len(toks) >= 5:
                    top = int(toks[4])
                continue
            if kind is None:
                kind = b"modern"
            for tok in toks:
                if not in_clause and tok.startswith(b"c"):
                    break
                if not in_clause:
                    if kind == b"cnf":
                        is_hard = False
                        clause_sat = False
                        in_clause = True
                        lit = int(tok)
                        if lit == 0:
                            if not clause_sat:
                                cost += 1
                            in_clause = False
                        else:
                            v = abs(lit)
                            bit = vals[v] if v <= n_bits else 0
                            if (lit > 0 and bit == 1) or (lit < 0 and bit == 0):
                                clause_sat = True
                    else:
                        if tok == b"h":
                            is_hard = True
                        else:
                            w = int(tok)
                            is_hard = (top > 0 and w >= top)
                        clause_sat = False
                        in_clause = True
                else:
                    lit = int(tok)
                    if lit == 0:
                        if not clause_sat:
                            if is_hard:
                                return False, "violated hard clause"
                            cost += 1
                        in_clause = False
                    elif not clause_sat:
                        v = abs(lit)
                        bit = vals[v] if v <= n_bits else 0
                        if (lit > 0 and bit == 1) or (lit < 0 and bit == 0):
                            clause_sat = True
    if cost != reported_cost:
        return False, f"cost mismatch: actual={cost} reported={reported_cost}"
    return True, "ok"


def parse_time_l(stderr: str) -> dict[str, str]:
    out = {"real": "", "user": "", "rss_bytes": "", "instructions": ""}
    m = re.search(r"([0-9.]+)\s+real\s+([0-9.]+)\s+user", stderr)
    if m:
        out["real"] = m.group(1)
        out["user"] = m.group(2)
    m = re.search(r"(\d+)\s+maximum resident set size", stderr)
    if m:
        out["rss_bytes"] = m.group(1)
    m = re.search(r"(\d+)\s+instructions retired", stderr)
    if m:
        out["instructions"] = m.group(1)
    return out


def parse_solver_output(stdout: str) -> dict:
    res: dict = {
        "status_line": "",
        "best_o": "",
        "model_bits": "",
        "conflicts": "",
        "decisions": "",
        "propagations": "",
        "lazy": {},
        "enc": {},
    }
    for line in stdout.splitlines():
        if line.startswith("s "):
            res["status_line"] = line[2:].strip()
        elif line.startswith("o "):
            res["best_o"] = line[2:].strip()
        elif line.startswith("v "):
            res["model_bits"] += line[2:].strip()
        elif line.startswith("c conflicts"):
            res["conflicts"] = line.split(":")[1].strip().split()[0]
        elif line.startswith("c decisions"):
            res["decisions"] = line.split(":")[1].strip().split()[0]
        elif line.startswith("c propagations"):
            res["propagations"] = line.split(":")[1].strip().split()[0]
        elif line.startswith("c acdc-lazy "):
            res["lazy"] = json.loads(line[len("c acdc-lazy "):])
        elif line.startswith("c acdc-encode "):
            res["enc"] = json.loads(line[len("c acdc-encode "):])
    return res


def run_one(binary: Path, bin_sha: str, item: tuple[str, str, str, str], arm_name: str, flags: list[str], wcnf_path: Path, log_dir: Path) -> dict:
    stratum, family, name, rel_file = item
    started = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    cmd = ["/usr/bin/time", "-l", str(binary), f"-cpu-lim={CPU_LIMIT}", *flags, str(wcnf_path)]
    try:
        proc = subprocess.run(cmd, capture_output=True, text=True, timeout=WALL_TIMEOUT)
        rc = proc.returncode
        stdout, stderr = proc.stdout, proc.stderr
    except subprocess.TimeoutExpired as exc:
        rc = -9
        stdout = (exc.stdout or b"").decode(errors="replace") if isinstance(exc.stdout, bytes) else (exc.stdout or "")
        stderr = (exc.stderr or b"").decode(errors="replace") if isinstance(exc.stderr, bytes) else (exc.stderr or "")
    ended = datetime.now().strftime("%Y-%m-%d %H:%M:%S")

    log_path = log_dir / f"{name}__{arm_name}.log"
    log_path.write_text(f"# cmd: {' '.join(cmd)}\n# rc: {rc}\n=== STDOUT ===\n{stdout}\n=== STDERR ===\n{stderr}\n")

    tinfo = parse_time_l(stderr)
    sinfo = parse_solver_output(stdout)

    status_line = sinfo["status_line"]
    if rc == 30 and status_line == "OPTIMUM FOUND":
        status = "ok"
        optimum = sinfo["best_o"]
        ok, msg = verify_model(wcnf_path, sinfo["model_bits"], int(optimum))
        model_ok = "1" if ok else f"FAIL:{msg}"
    elif rc == 20 and status_line == "UNSATISFIABLE":
        status = "unsat"
        optimum = ""
        model_ok = "1"
    elif rc == 1 or rc == -9 or "INTERRUPTED" in stdout:
        status = "timeout"
        optimum = ""
        model_ok = ""
    else:
        status = f"err({rc})"
        optimum = ""
        model_ok = ""

    lz = sinfo["lazy"]
    ec = sinfo["enc"]
    return {
        "stratum": stratum,
        "family": family,
        "name": name,
        "file": rel_file,
        "arm": arm_name,
        "binary_sha": bin_sha,
        "cpu_limit": CPU_LIMIT,
        "status": status,
        "exit_code": rc,
        "optimum": optimum,
        "best_o": sinfo["best_o"],
        "model_ok": model_ok,
        "user": tinfo["user"],
        "real": tinfo["real"],
        "instructions": tinfo["instructions"],
        "rss_bytes": tinfo["rss_bytes"],
        "conflicts": sinfo["conflicts"],
        "decisions": sinfo["decisions"],
        "propagations": sinfo["propagations"],
        "lazy_cons": lz.get("cons", ""),
        "lazy_strict": lz.get("strict", ""),
        "lazy_nonstrict": lz.get("nonstrict", ""),
        "lazy_units": lz.get("units", ""),
        "lazy_h_clauses": lz.get("h_clauses", ""),
        "lazy_s_clauses": lz.get("s_clauses", ""),
        "lazy_open_nodes": lz.get("open_nodes", ""),
        "lazy_checks": lz.get("checks", ""),
        "lazy_evals": lz.get("evals", ""),
        "lazy_conflicts": lz.get("conflicts", ""),
        "lazy_ns_conflicts": lz.get("ns_conflicts", ""),
        "lazy_unit_conflicts": lz.get("unit_conflicts", ""),
        "lazy_level0_unsat": lz.get("level0_unsat", ""),
        "lazy_lit_sum": lz.get("lit_sum", ""),
        "lazy_rebuilds": lz.get("rebuilds", ""),
        "lazy_init_cpu": lz.get("init_cpu", ""),
        "lazy_rebuild_cpu": lz.get("rebuild_cpu", ""),
        "enc_clauses": ec.get("clauses", ""),
        "enc_aux": ec.get("aux", ""),
        "enc_time": ec.get("time", ""),
        "started": started,
        "ended": ended,
    }


def cmd_run(jobs: int) -> None:
    RAW_DIR.mkdir(parents=True, exist_ok=True)
    log_dir = RAW_DIR / "logs"
    input_dir = RAW_DIR / "inputs"
    log_dir.mkdir(exist_ok=True)
    input_dir.mkdir(exist_ok=True)

    frozen_bin = RAW_DIR / "maxacdc_release"
    if not frozen_bin.exists():
        shutil.copy2(BINARY_SRC, frozen_bin)
    bin_sha = sha12(frozen_bin)

    done: set[tuple[str, str]] = set()
    if CSV_PATH.exists():
        with CSV_PATH.open() as f:
            for r in csv.DictReader(f):
                done.add((r["name"], r["arm"]))
    else:
        with CSV_PATH.open("w", newline="") as f:
            csv.DictWriter(f, fieldnames=FIELDS).writeheader()

    print(f"Preparing {len(INSTANCES)} inputs (binary {bin_sha})...", flush=True)
    prepared: dict[str, Path] = {}
    for item in INSTANCES:
        prepared[item[2]] = prepare_input(item[3], item[2], input_dir)

    tasks = []
    for item in INSTANCES:
        for arm_name, flags in ARMS:
            if (item[2], arm_name) not in done:
                tasks.append((item, arm_name, flags, prepared[item[2]]))

    print(f"Running {len(tasks)} remaining runs ({len(done)} already done) with {jobs} jobs...", flush=True)
    lock = threading.Lock()
    completed = 0
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        futs = {
            pool.submit(run_one, frozen_bin, bin_sha, item, arm_name, flags, wpath, log_dir): (item[2], arm_name)
            for item, arm_name, flags, wpath in tasks
        }
        for fut in as_completed(futs):
            row = fut.result()
            completed += 1
            with lock:
                with CSV_PATH.open("a", newline="") as f:
                    csv.DictWriter(f, fieldnames=FIELDS).writerow(row)
            lz_c = row["lazy_conflicts"] or "-"
            print(
                f"[{completed:2d}/{len(tasks)}] {row['name']:28s} {row['arm']:10s} "
                f"status={row['status']:7s} opt={row['optimum'] or row['best_o']:6s} "
                f"ok={row['model_ok']:2s} user={row['user']:>7s}s rss={int(row['rss_bytes']) / 1048576 if row['rss_bytes'] else 0:6.1f}MiB "
                f"confl={row['conflicts']:>8s} lazy_cuts={lz_c}",
                flush=True,
            )

    # Clean decompressed scratch copies once complete.
    shutil.rmtree(input_dir, ignore_errors=True)
    print("Done.", flush=True)


def gmean(vals: list[float]) -> float:
    return math.exp(sum(math.log(v) for v in vals) / len(vals)) if vals else float("nan")


def cmd_report() -> None:
    if not CSV_PATH.exists():
        print("No results yet.")
        return
    rows: dict[tuple[str, str], dict] = {}
    with CSV_PATH.open() as f:
        for r in csv.DictReader(f):
            rows[(r["name"], r["arm"])] = r

    # Verify all solved optima match across arms
    for _, _, name, _ in INSTANCES:
        opts = {rows[(name, a)]["optimum"] for a, _ in ARMS if (name, a) in rows and rows[(name, a)]["status"] == "ok"}
        if len(opts) > 1:
            print(f"WARNING: optimum mismatch on {name}: {opts}")
        for a, _ in ARMS:
            r = rows.get((name, a))
            if r and r["status"] == "ok" and r["model_ok"] != "1":
                print(f"WARNING: model check failed on {name} {a}: {r['model_ok']}")

    print(f"{'Stratum':15s} {'Instance':28s} {'plain':>8s} {'eager':>14s} {'lazy':>14s} {'lazy_after':>14s} {'lazy_cuts':>10s} {'mean_len':>8s}")
    print("-" * 108)

    by_stratum: dict[str, dict[str, list[float]]] = {}
    overall_time: dict[str, list[float]] = {a: [] for a, _ in ARMS if a != "plain"}
    overall_instr: dict[str, list[float]] = {a: [] for a, _ in ARMS if a != "plain"}
    overall_rss: dict[str, list[float]] = {a: [] for a, _ in ARMS if a != "plain"}
    solved = {a: 0 for a, _ in ARMS}

    for stratum, _, name, _ in INSTANCES:
        by_stratum.setdefault(stratum, {a: [] for a, _ in ARMS if a != "plain"})
        pr = rows.get((name, "plain"))
        if not pr:
            continue
        if pr["status"] == "ok":
            solved["plain"] += 1
        pu = float(pr["user"]) if pr["user"] else float("nan")
        pi = float(pr["instructions"]) if pr["instructions"] else float("nan")
        pm = float(pr["rss_bytes"]) if pr["rss_bytes"] else float("nan")
        p_str = f"{pu:6.1f}s" if pr["status"] == "ok" else f">{CPU_LIMIT}s"

        cols = []
        for a in ("eager", "lazy", "lazy_after"):
            r = rows.get((name, a))
            if not r:
                cols.append(f"{'-':>14s}")
                continue
            if r["status"] == "ok":
                solved[a] += 1
            u = float(r["user"]) if r["user"] else float("nan")
            if r["status"] == "ok" and pr["status"] == "ok" and pu > 0:
                ratio = u / pu
                by_stratum[stratum][a].append(ratio)
                overall_time[a].append(ratio)
                if r["instructions"] and pi > 0:
                    overall_instr[a].append(float(r["instructions"]) / pi)
                if r["rss_bytes"] and pm > 0:
                    overall_rss[a].append(float(r["rss_bytes"]) / pm)
                cols.append(f"{u:6.1f}s({ratio:4.2f}x)")
            elif r["status"] == "ok":
                cols.append(f"{u:6.1f}s(WIN!)")
            else:
                cols.append(f">{CPU_LIMIT}s(TO)")

        lr = rows.get((name, "lazy"), {})
        lcuts = lr.get("lazy_conflicts", "")
        llits = lr.get("lazy_lit_sum", "")
        mlen = f"{int(llits)/int(lcuts):5.1f}" if lcuts and int(lcuts) > 0 else "-"
        print(f"{stratum:15s} {name:28s} {p_str:>8s} {cols[0]:>14s} {cols[1]:>14s} {cols[2]:>14s} {lcuts or '-':>10s} {mlen:>8s}")

    print("-" * 108)
    print(f"Solved (/{len(INSTANCES)}): " + ", ".join(f"{a}={solved[a]}" for a, _ in ARMS))
    print("\nGeometric mean CPU time ratio vs plain (on pairs where both solve):")
    for stratum in sorted(by_stratum):
        parts = [f"{a}={gmean(by_stratum[stratum][a]):.2f}x (n={len(by_stratum[stratum][a])})" for a in ("eager", "lazy", "lazy_after")]
        print(f"  {stratum:15s}: " + "  |  ".join(parts))
    print("  OVERALL CPU    : " + "  |  ".join(f"{a}={gmean(overall_time[a]):.2f}x (n={len(overall_time[a])})" for a in ("eager", "lazy", "lazy_after")))
    print("  OVERALL INSTR  : " + "  |  ".join(f"{a}={gmean(overall_instr[a]):.2f}x" for a in ("eager", "lazy", "lazy_after")))
    print("  OVERALL RSS    : " + "  |  ".join(f"{a}={gmean(overall_rss[a]):.2f}x (max {max(overall_rss[a]):.2f}x)" for a in ("eager", "lazy", "lazy_after") if overall_rss[a]))


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["run", "report"])
    ap.add_argument("--jobs", type=int, default=JOBS)
    args = ap.parse_args()
    if args.cmd == "run":
        cmd_run(args.jobs)
    else:
        cmd_report()


if __name__ == "__main__":
    main()
