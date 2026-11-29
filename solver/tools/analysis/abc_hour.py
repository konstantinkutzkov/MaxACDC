#!/usr/bin/env python3
"""Run the one-hour, three-arm unweighted pilot. Reuse --out to resume an interrupted run.

Give --manifest a CSV with family,instance,hash,input,role and optional known optimum.
Relative inputs resolve from the repository root. Fixture decompression and independent
model checking are outside each solver's clock. runs.csv includes pending and active jobs.
"""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timezone
import fcntl
import hashlib
import json
import lzma
from pathlib import Path
import re
import shutil
import signal
import sys
import tempfile
import threading

sys.path.insert(0, str(Path(__file__).resolve().parent))
import c19_dev as dev
from c53_compare import run_process, search_seconds
from c53_fix import CONFIGS

ARMS = {"A": ["-no-acdc-low-degree"], "B": [], "C": list(CONFIGS["current"])}
ORDERS = ("ABC", "BCA", "CAB", "ACB", "CBA", "BAC")
FIELDS = ("family instance hash role arm position status attempt started ended cpu_user_s cpu_system_s "
          "wall_s prep_cpu_s search_cpu_s optimum incumbent lower_bound verified_model exit rss_mib "
          "conflicts eliminated log error").split()
COMPLETED = {"optimum", "unsat", "wall-limit", "cpu-limit"}


def stamp():
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def atomic_text(path, contents):
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_text(contents)
    tmp.replace(path)


def run_cell(binary, case_path, flags, limit, log, lock_fd):
    cmd = [str(binary), *flags, f"-cpu-lim={limit}", str(case_path)]
    rc, expired, usage, elapsed = run_process(cmd, log, limit, pass_fds=(lock_fd,))
    output = log.read_text(errors="replace")
    row = dict(exit=rc, cpu_user_s=round(usage.ru_utime, 6), cpu_system_s=round(usage.ru_stime, 6),
               wall_s=round(elapsed, 6), rss_mib=round(usage.ru_maxrss / (2**20 if sys.platform == "darwin" else 1024), 2))
    costs = re.findall(r"^o (\d+)\s*$", output, re.M)
    row["incumbent"] = costs[-1] if costs else ""
    row["lower_bound"] = dev.last_lb(output)
    for prefix, counter, column in (("c prep ", "total", "prep_cpu_s"),
                                    ("c low-degree ", "eliminated", "eliminated")):
        raw = re.findall("^" + prefix + r"(\{[^\n]*\})$", output, re.M)
        if raw:
            row[column] = json.loads(raw[-1])[counter]
    if "prep_cpu_s" in row:
        row["search_cpu_s"] = search_seconds(usage.ru_utime - row["prep_cpu_s"])
    conflicts = re.findall(r"^c conflicts\s*:\s*(\d+)", output, re.M)
    row["conflicts"] = conflicts[-1] if conflicts else ""
    if expired or elapsed > limit:
        row["status"] = "wall-limit"
    elif rc == -signal.SIGXCPU or (rc == 1 and "INTERRUPTED" in output and
                                   usage.ru_utime + usage.ru_stime >= max(0, limit - 1)):
        row["status"] = "cpu-limit"
    elif rc == 30 and re.search(r"^s OPTIMUM FOUND$", output, re.M):
        error = dev.check_model(str(case_path), output)
        row.update(status="error" if error else "optimum", optimum=row["incumbent"],
                   verified_model="no" if error else "yes", error=error)
    elif rc == 20 and re.search(r"^s UNSATISFIABLE$", output, re.M):
        row["status"] = "unsat"
    else:
        row.update(status="error", error=f"unexpected solver exit {rc}")
    return row


def benchmark(args, run_lock, *, arms=None, orders=None, instances=()):
    if arms is None:
        arms = ARMS
    if orders is None:
        orders = ORDERS
    out = args.out
    out.joinpath("logs").mkdir(exist_ok=True)
    binary = out / "maxacdc_release"
    if not binary.exists():
        tmp = binary.with_suffix(".tmp")
        shutil.copy2(args.binary, tmp)
        tmp.replace(binary)
    with args.manifest.open(newline="") as source:
        reader = csv.DictReader(source)
        required = {"family", "instance", "hash", "input", "role"}
        if not required.issubset(reader.fieldnames or ()):
            raise ValueError(f"missing manifest columns: {required.difference(reader.fieldnames or ())}")
        cases = list(reader)
    if instances:
        requested = set(instances)
        missing = requested - {key for case in cases for key in (case["instance"], case["hash"])}
        if missing:
            raise ValueError(f"unknown instance name or catalogue hash: {', '.join(sorted(missing))}")
        cases = [c for c in cases if c["instance"] in requested or c["hash"] in requested]
    if not cases or len({case["hash"] for case in cases}) != len(cases):
        raise ValueError("supply a nonempty roster with distinct catalogue IDs")
    for case in cases:
        path = dev.REPO / case["input"]
        case["source_sha256"] = sha256(path)
        expected = case.get("optimum", "").strip()
        case["optimum"] = "" if expected.lower() in ("", "unknown") else str(int(expected))
    spec = dict(binary_sha256=sha256(binary), arms=arms, seed="solver default", cpu_limit_s=args.limit,
                wall_limit_s=args.limit, arm_orders=orders, cases=cases)
    config = out / "config.json"
    spec_text = json.dumps(spec, indent=2, sort_keys=True) + "\n"
    if config.exists() and config.read_text() != spec_text:
        raise ValueError("configuration, frozen binary, roster or source bytes changed; select a new output directory")
    atomic_text(config, spec_text)
    states = {}
    csv_path = out / "runs.csv"
    if csv_path.exists():
        with csv_path.open(newline="") as src:
            states = {(r["hash"], r["arm"]): r for r in csv.DictReader(src)}
    for idx, case in enumerate(cases):
        for pos, arm in enumerate(orders[idx % len(orders)], 1):
            states.setdefault((case["hash"], arm), dict(family=case["family"], instance=case["instance"],
                              hash=case["hash"], role=case["role"], arm=arm, position=pos, status="pending", attempt=0))
    mutex = threading.Lock()

    def save():
        tmp = csv_path.with_suffix(".csv.tmp")
        with tmp.open("w", newline="") as dest:
            writer = csv.DictWriter(dest, fieldnames=FIELDS, lineterminator="\n")
            writer.writeheader()
            writer.writerows(states.values())
        tmp.replace(csv_path)

    save()

    def solve(item):
        idx, case = item
        arm_order = orders[idx % len(orders)]
        if all(states[case["hash"], a]["status"] in COMPLETED for a in arm_order):
            return
        source = dev.REPO / case["input"]
        with tempfile.TemporaryDirectory(prefix="abc-hour-") as tmp:
            path = source
            if source.suffix == ".xz":
                path = Path(tmp) / "input.wcnf"
                with lzma.open(source, "rb") as src, path.open("wb") as dest:
                    shutil.copyfileobj(src, dest, length=1024 * 1024)
            for arm in arm_order:
                cell = states[case["hash"], arm]
                if cell["status"] in COMPLETED:
                    continue
                attempt = int(cell["attempt"]) + 1
                log = out / "logs" / f"{idx+1:02d}.{arm}.{attempt}.txt"
                with mutex:
                    for key in FIELDS[FIELDS.index("started"):]:
                        cell.pop(key, None)
                    cell.update(status="running", attempt=attempt, started=stamp(), log=str(log.relative_to(out)))
                    save()
                try:
                    result = run_cell(binary, path, arms[arm], args.limit, log, run_lock.fileno())
                    if case["optimum"] and result["status"] in ("optimum", "unsat"):
                        if result.get("optimum") != case["optimum"]:
                            result.update(status="error", error=f"known optimum {case['optimum']} disagrees")
                except Exception as exc:
                    result = dict(status="error", error=str(exc))
                with mutex:
                    cell.update(result, ended=stamp())
                    save()
                print(f"{case['family']} {case['instance']} {arm}: {cell['status']} {cell.get('wall_s','')} s", flush=True)

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        list(pool.map(solve, enumerate(cases)))
    failed = [cell for cell in states.values() if cell["status"] not in COMPLETED]
    disagreements = []
    for case in cases:
        proved = {(r["status"], str(r.get("optimum", ""))) for arm in arms
                  if (r := states[case["hash"], arm])["status"] in ("optimum", "unsat")}
        if len(proved) > 1:
            disagreements.append(case["instance"])
    if failed or disagreements:
        raise ValueError(f"{len(failed)} erroneous cells; differing answers on {disagreements}")
    return 0


def run_locked(args, **options):
    args.out = args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=True)
    # Live solvers inherit this lock. Even a crashed controller cannot leave an orphan
    # consuming resources while a resumed run launches a second copy of that cell.
    with (args.out / ".run.lock").open("a") as run_lock:
        try:
            fcntl.flock(run_lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise SystemExit(f"already running in {args.out}")
        return benchmark(args, run_lock, **options)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--manifest", required=True, type=Path)
    p.add_argument("--out", required=True, type=Path)
    p.add_argument("--binary", type=Path, default=dev.SOLVER / "maxacdc/code/simp/maxacdc_release")
    p.add_argument("--limit", type=int, default=3600)
    p.add_argument("--jobs", type=int, default=3, choices=(1, 2, 3))
    p.add_argument("--arms", choices=("ABC", "AC"), default="ABC")
    p.add_argument("--instance", action="append", default=[], help="select an exact instance name or catalogue hash (repeatable)")
    args = p.parse_args()
    if args.limit < 1:
        p.error("--limit must be positive")
    arms = {name: ARMS[name] for name in args.arms}
    orders = ORDERS if args.arms == "ABC" else ("AC", "CA")
    return run_locked(args, arms=arms, orders=orders, instances=args.instance)


if __name__ == "__main__":
    sys.exit(main())
