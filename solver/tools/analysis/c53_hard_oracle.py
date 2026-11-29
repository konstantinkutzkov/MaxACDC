#!/usr/bin/env python3
"""C53 regression panel for hard infeasibility, objective costs and model validity.

  python3 -I solver/tools/analysis/c53_hard_oracle.py --build baseline=/path/to/binary \
      --build fixed=/path/to/fixed_binary --audit fixed --out /tmp/new-oracle-run

The generator uses seed 28112026 and checks 48 small hard CNFs, each paired with four
different soft objectives. The first signed parity cycle is inconsistent, independent
random hard CNFs are selected for infeasibility, and planted assignments and broken
parity cycles supply feasible controls. Soft weights are all one. The same 192 WCNFs
go to every binary; --audit adds one opt-in C53 configuration to the named build.
The output includes the generated inputs, individual verdicts, failed logs and summary.csv.
"""
import argparse
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
from itertools import product
from pathlib import Path
import random
import re
import shutil
import signal
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent)]
import brute
import c19_dev as D
from solver_input import original_input_flags  # noqa: E402
from c53_fix import CONFIGS
import wcnf

SEED = 28112026
CONFIGURATIONS = {
    "plain": [], "encode": ["-acdc-encode"], "current": CONFIGS["current"],
    "p0": CONFIGS["p0"], "p1": CONFIGS["p1"], "p2": CONFIGS["p2"],
    "after": CONFIGS["current"] + ["-acdc-encode-after"],
}
FAILURES = ("false_optimum", "false_unsat", "invalid_cost_or_model", "segv", "other")


def write_csv(path, rows):
    with path.open("w", newline="") as dest:
        writer = csv.DictWriter(dest, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)


def hard_models(n, clauses):
    for values in product((False, True), repeat=n):
        if all(any(values[abs(k)-1] == (k > 0) for k in clause) for clause in clauses):
            yield values


def generate(directory):
    directory.mkdir()
    rng = random.Random(SEED)
    records = []
    for i in range(48):
        n = rng.randint(6, 9)
        variables = list(range(1, n+1))
        rng.shuffle(variables)
        signs = {v: rng.choice((-1, 1)) for v in variables}
        def clause(size):
            return [rng.choice((-1, 1)) * v for v in rng.sample(variables, size)]
        mode = i % 4
        if mode in (0, 3):
            cycle = variables[:rng.randint(3, n-1)] if mode == 0 else variables
            cycle = [v * signs[v] for v in cycle]
            hard = []
            for j, x in enumerate(cycle):
                y = cycle[(j+1) % len(cycle)] * (-1 if j+1 == len(cycle) else 1)
                hard.extend([[-x, y], [x, -y]])
            if mode == 0:
                hard.extend(clause(rng.choice((2, 3))) for _ in range(n))
            else:
                hard.pop(rng.randrange(len(hard)))
        elif mode == 1:
            while True:
                hard = [clause(rng.choice((2, 2, 2, 3))) for _ in range(3*n)]
                if next(hard_models(n, hard), None) is None:
                    break
        else:
            model = [rng.choice((True, False)) for _ in variables]
            hard = []
            while len(hard) < 2*n:
                c = clause(rng.choice((2, 2, 3)))
                if any(model[abs(v)-1] == (v > 0) for v in c):
                    hard.append(c)
        rng.shuffle(hard)
        assert (next(hard_models(n, hard), None) is not None) == (mode >= 2)
        for kind in ("none", "unit", "binary", "mixed"):
            # The historical filename 'binary' denotes nonunit-only (length two or three).
            soft = []
            if kind in ("unit", "mixed"):
                soft.extend([[v * rng.choice((-1, 1))] for v in variables])
            if kind in ("binary", "mixed"):
                soft.extend(clause(rng.choice((2, 2, 3))) for _ in range(2*n))
            clauses = [("h", c) for c in hard] + [("1", c) for c in soft]
            rng.shuffle(clauses)
            path = directory / f"{i:02d}-{kind}.wcnf"
            path.write_text("".join(w + " " + " ".join(map(str, c)) + " 0\n" for w, c in clauses))
            ref = brute.solve(wcnf.read(str(path)), max_vars=9)
            expected = str(ref.get("cost", "UNSAT"))
            assert (expected != "UNSAT") == (mode >= 2)
            records.append(dict(file=path.name, soft=kind, hard_generator=mode, expected=expected,
                                sha256=hashlib.sha256(path.read_bytes()).hexdigest()))
    return records


def check_one(binary, inputs, logs, options, item):
    case, cfg = item
    path = inputs / case["file"]
    try:
        result = subprocess.run([str(binary), *options[cfg], str(path)], stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, errors="replace", timeout=8)
        output, rc = result.stdout, result.returncode
    except subprocess.TimeoutExpired as exc:
        output, rc = (exc.stdout or b"").decode(errors="replace"), "timeout"
    statuses = re.findall(r"^s (.+)$", output, re.M)
    costs = re.findall(r"^o (\d+)\s*$", output, re.M)
    status, cost = (statuses[-1] if statuses else ""), (costs[-1] if costs else "")
    expected = case["expected"]
    err = ""
    if expected == "UNSAT":
        if status != "UNSATISFIABLE" or rc != 20:
            err = "false optimum" if status == "OPTIMUM FOUND" else "status"
    elif status != "OPTIMUM FOUND" or rc != 30:
        err = "false hard UNSAT" if status == "UNSATISFIABLE" else "status"
    elif cost != expected:
        err = "wrong or missing cost"
    else:
        err = D.check_model(str(path), output)
    if err:
        (logs / f"{path.stem}-{cfg}.txt").write_text(output)
    return dict(case=path.name, soft=case["soft"], cfg=cfg, expected=expected,
                RC=rc, reported=status, cost=cost, err=err)


def summarize(rows, name, sha):
    groups = defaultdict(Counter)
    for row in rows:
        g = groups[(row["cfg"], "unsat" if row["expected"] == "UNSAT" else "sat")]
        if not row["err"]:
            key = "correct"
        elif row["err"] == "false optimum":
            key = "false_optimum"
        elif row["err"] == "false hard UNSAT":
            key = "false_unsat"
        elif str(row["RC"]) == str(-signal.SIGSEGV):
            key = "segv"
        elif row["err"] == "status":
            key = "other"
        else:
            key = "invalid_cost_or_model"
        g[key] += 1
    result = []
    for (config, hard), counts in sorted(groups.items()):
        incorrect = sum(counts[k] for k in FAILURES)
        result.append(dict(seed=SEED, build=name, binary_sha=sha, config=config, hard=hard,
                           cases=counts["correct"]+incorrect, correct=counts["correct"], incorrect=incorrect,
                           **{k: counts[k] for k in FAILURES}))
    return result


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--build", action="append", required=True, metavar="NAME=BINARY")
    ap.add_argument("--audit", action="append", default=[], metavar="NAME")
    ap.add_argument("--out", type=Path, required=True, help="fresh directory for this run")
    ap.add_argument("--jobs", type=int, default=2)
    args = ap.parse_args()
    builds = {}
    for pair in args.build:
        name, sep, file = pair.partition("=")
        if not sep or not re.fullmatch(r"[A-Za-z0-9_-]+", name) or name in builds or not Path(file).is_file():
            ap.error(f"invalid or duplicate build {pair}")
        builds[name] = Path(file)
    if set(args.audit) - builds.keys() or args.jobs < 1:
        ap.error("use positive jobs and an existing build name for --audit")
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    cases = generate(out / "inputs")
    write_csv(out / "inputs.csv", cases)
    summary = []
    for name, source in builds.items():
        build_dir = out / name
        build_dir.mkdir()
        binary = Path(shutil.copy2(source, build_dir / "solver"))
        opts = dict(CONFIGURATIONS)
        opts["plain"] = original_input_flags(binary)
        if name in args.audit:
            opts["audit"] = CONFIGS["p0"] + ["-acdc-prep-audit"]
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            rows = list(pool.map(lambda item: check_one(binary, out / "inputs", build_dir, opts, item),
                                 product(cases, opts)))
        write_csv(build_dir / "runs.csv", rows)
        summary.extend(summarize(rows, name, D.sha(binary)))
        print(name, len(rows), "calls,", sum(bool(r["err"]) for r in rows), "failed", flush=True)
    write_csv(out / "summary.csv", summary)
    return int(any(row["incorrect"] for row in summary))


if __name__ == "__main__":
    sys.exit(main())
