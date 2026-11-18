#!/usr/bin/env python3
"""C20: one instance looked at closely: named configurations, several seeds, a long limit (solver/PLAN.md, C20).
Run in solver/:

    python3 tools/analysis/c20_single.py run --label NAME --instance PATH --binary PATH --seeds 1 2 3 --limit 600 \\
        --config maxcdcl= --config all=-acdc-encode --config gate="-acdc-encode -acdc-max-delay=5" [--jobs 6]
    python3 tools/analysis/c20_single.py report --label NAME

Each configuration is name=switches (empty switches: MaxCDCL, the fork without switches). The binary is copied once
per label into results/raw/c20_single_<label>/ with the complete stdout of each run (not committed); every row goes to
results/c20_single_<label>.csv, with the course of the best cost (o_trace) and the last lower bound (lb).
C20 (17 Nov): a run with -init-ub=<cost> at the optimum only proves that nothing costs less (exit code 20, no model;
status ok, see c19_dev.run_one); a solved run of MaxCDCL (empty switches) also goes to the store
(results/maxcdcl_baseline.csv, source c20_single) unless the store already holds its instance and seed.
"""
import argparse
import math
import shlex
import shutil
import sys
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402

RES = D.RES


def do_run(a):
    raw = RES / "raw" / f"c20_single_{a.label}"
    (raw / "out").mkdir(parents=True, exist_ok=True)
    frozen = raw / "maxacdc"
    bsha = D.sha(a.binary)
    if frozen.exists() and D.sha(frozen) != bsha:
        sys.exit(f"{frozen} holds another binary; a label belongs to one binary")
    if not frozen.exists():
        shutil.copy2(a.binary, frozen)
    out_csv = RES / f"c20_single_{a.label}.csv"
    configs = [c.split("=", 1) for c in a.config]
    D.check_label(raw, dict(binary=bsha, instance=a.instance, limit=a.limit,
                            configs={name: shlex.split(flags) for name, flags in configs}), grow=("configs",))
    done = {(r["config"], int(r["seed"])) for r in D.read(out_csv)}
    jobs = [(name, shlex.split(flags), s) for name, flags in configs for s in a.seeds if (name, s) not in done]
    print(f"{len(jobs)} runs on {Path(a.instance).name} ({bsha}), {a.limit} s", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()

    def task(j):
        name, flags, seed = j
        sub = raw / "out" / name
        sub.mkdir(parents=True, exist_ok=True)
        row = D.run_one(frozen, a.instance, flags, seed, a.limit, sub)
        row.update(group="c20_single", family=a.label, instance=a.instance, config=name, seed=seed, limit=a.limit,
                   binary_sha=bsha, commit=cm)
        return row, flags

    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for f in as_completed([ex.submit(task, j) for j in jobs]):
            row, flags = f.result()
            D.append(out_csv, [row], D.FIELDS)
            if not flags and row["status"] == "ok" and (row["instance"], row["seed"]) not in D.stored_by_path():
                srow = {k: row.get(k, "") for k in D.mb.FIELDS}
                srow.update(path=row["instance"], optimum=row["best"], source="c20_single")
                D.mb.append([srow])
            print(f"  {row['config']:10s} s{row['seed']} {row['status']:8s} {float(row['user'] or 0):7.1f} s, "
                  f"{row['conflicts']} conflicts, best {row['best'] or '-'}, lb {row['lb'] or '-'}, "
                  f"{time.time() - t0:.0f} s in all", flush=True)
    return 0


def do_report(a):
    rows = D.read(RES / f"c20_single_{a.label}.csv")
    by = {}
    for r in rows:
        by.setdefault(r["config"], []).append(r)
    print(f"| configuration | seed | status | CPU s | conflicts | conflicts per s | instructions | best | lower bound | "
          f"time of the last better solution |")
    print("|---|---:|---|---:|---:|---:|---:|---:|---:|---:|")
    for name, rs in by.items():
        for r in sorted(rs, key=lambda r: int(r["seed"])):
            u = float(r["user"] or 0)
            last = r["o_trace"].split()[-1].split(":")[0] if r["o_trace"] else "-"
            print(f"| {name} | {r['seed']} | {r['status']} | {u:.1f} | {r['conflicts']} | "
                  f"{int(r['conflicts']) / u if u else 0:.0f} | {float(r['instructions']):.3g} | {r['best'] or '-'} | "
                  f"{r['lb'] or '-'} | {last} |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("run")
    p.add_argument("--label", required=True)
    p.add_argument("--instance", required=True)
    p.add_argument("--binary", required=True)
    p.add_argument("--seeds", type=int, nargs="+", default=[1])
    p.add_argument("--limit", type=int, default=600)
    p.add_argument("--config", action="append", required=True, help="name=switches")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    p = sub.add_parser("report")
    p.add_argument("--label", required=True)
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
