#!/usr/bin/env python3
"""The permanent store of MaxCDCL's runs: results/maxcdcl_baseline.csv (the user, 12 Nov: "we must run MaxCDCL only
once and record the number of instructions permanently for each instance. Not these constant reruns").

    python3 tools/analysis/maxcdcl_baseline.py import-c13            # the plain rows of results/c13_grid.csv
    python3 tools/analysis/maxcdcl_baseline.py run --instance NAME=PATH [NAME=PATH ...] [--seeds 30] [--jobs 4]
    python3 tools/analysis/maxcdcl_baseline.py show

MaxCDCL is the fork with its ACDC encoder and low-degree input pass disabled, run with -rnd-seed under /usr/bin/time -l, as in the
grids (tools/analysis/c13_grid.py). A run is made only for an (instance, seed) pair that is not in the store, and a
stored row is never replaced: the grids read MaxCDCL's numbers from here and never run it again. Its search does not
depend on our switches (the runs without them repeat the earlier grids' conflicts, decisions and propagations); the
instructions of a binary with more of our code (counters) differ by a few tenths of a percent, so each row keeps the
hash of its binary. A different build (the release build for the evaluation) would get its own store, filled once.
An instance is named once, with its path relative to the repository; a name with another path is an error.

Other scripts: `load()` gives {(instance, seed): row}.
"""
import argparse
import csv
import statistics
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import c13_grid as g  # noqa: E402

STORE = g.SOLVER_DIR / "results" / "maxcdcl_baseline.csv"
FIELDS = ["instance", "path", "seed", "status", "exit_code", "optimum", "instructions", "cycles", "rss", "real", "user",
          "conflicts", "decisions", "propagations", "binary_sha", "commit", "source"]


def load(path=STORE):
    """{(instance, seed): row} of the store."""
    return {(r["instance"], int(r["seed"])): r for r in g.read_rows(path)}


def paths_of(rows):
    """instance -> path, checking that each name has one path."""
    out = {}
    for r in rows:
        p = out.setdefault(r["instance"], r["path"])
        if p != r["path"]:
            sys.exit(f"instance {r['instance']} has two paths in the store: {p} and {r['path']}")
    return out


def append(rows, path=STORE):
    new_file = not Path(path).exists()
    with open(path, "a", newline="") as f:
        w = csv.DictWriter(f, fieldnames=FIELDS, extrasaction="ignore")
        if new_file:
            w.writeheader()
        for r in rows:
            w.writerow(r)


def do_import_c13(a):
    stored = load(a.store)
    known = paths_of(stored.values())
    rows = []
    for r in g.read_rows(g.SOLVER_DIR / "results" / "c13_grid.csv"):
        if r["config"] != "plain":
            continue
        key = (r["instance"], int(r["seed"]))
        path = g.INSTANCES[r["instance"]]
        if known.get(r["instance"], path) != path:
            sys.exit(f"instance {r['instance']}: the store has another path")
        if key in stored:
            continue
        row = {k: r.get(k, "") for k in FIELDS}
        row.update(path=path, source="c13_grid")
        rows.append(row)
    append(rows, a.store)
    print(f"imported {len(rows)} rows from results/c13_grid.csv into {a.store}")
    return 0


def do_run(a):
    stored = load(a.store)
    known = paths_of(stored.values())
    instances = {}
    for item in a.instance:
        name, _, path = item.partition("=")
        if not path or not (g.REPO_DIR / path).exists():
            sys.exit(f"--instance {item}: give NAME=PATH, with PATH relative to the repository and existing")
        if known.get(name, path) != path:
            sys.exit(f"instance {name}: the store has the path {known[name]}")
        instances[name] = path
    g.INSTANCES = instances
    g.CONFIGS = {"plain": []}
    commit = subprocess.run(["git", "rev-parse", "--short", "HEAD"], capture_output=True, text=True,
                            cwd=g.SOLVER_DIR).stdout.strip()
    tmp = Path(a.store).with_suffix(".running.csv")
    if tmp.exists():
        tmp.unlink()
    # g.do_run writes its rows to its own CSV; the missing pairs only, then they are copied into the store
    jobs_left = [(n, s) for n in instances for s in range(a.seed_start, a.seed_start + a.seeds) if (n, s) not in stored]
    print(f"{len(jobs_left)} runs of MaxCDCL to make; {len(stored)} rows in the store")
    if not jobs_left or a.dry_run:
        return 0
    ga = argparse.Namespace(binary=a.binary, csv=str(tmp), seeds=a.seeds, seed_start=a.seed_start,
                            instances=list(instances), configs=["plain"], jobs=a.jobs, timeout=a.timeout, dry_run=False)
    # pairs that are stored must not run again: mark them done in the temporary file's view
    done_rows = [{**{k: "" for k in g.COLUMNS}, "instance": n, "config": "plain", "seed": s, "status": "stored"}
                 for (n, s) in stored if n in instances]
    with open(tmp, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=g.COLUMNS, extrasaction="ignore")
        w.writeheader()
        for r in done_rows:
            w.writerow(r)
    g.do_run(ga)
    new = []
    for r in g.read_rows(tmp):
        if r["status"] == "stored":
            continue
        row = {k: r.get(k, "") for k in FIELDS}
        row.update(path=instances[r["instance"]], commit=commit, source="maxcdcl_baseline.py")
        new.append(row)
    append(new, a.store)
    tmp.unlink()
    print(f"stored {len(new)} new rows in {a.store}")
    return 0


def do_show(a):
    rows = list(load(a.store).values())
    by = {}
    for r in rows:
        by.setdefault(r["instance"], []).append(r)
    print("| instance | seeds | solved | optimum | instructions (median, billions) | user s (median) | binary | source |")
    print("|---|---:|---:|---|---:|---:|---|---|")
    for name, rs in sorted(by.items()):
        ok = [r for r in rs if r["status"] == "ok"]
        opt = sorted({r["optimum"] for r in ok})
        ins = statistics.median(float(r["instructions"]) for r in ok) / 1e9 if ok else float("nan")
        us = statistics.median(float(r["user"]) for r in ok) if ok else float("nan")
        print(f"| {name} | {len(rs)} | {len(ok)} | {','.join(opt)} | {ins:.2f} | {us:.2f} | "
              f"{','.join(sorted({r['binary_sha'] for r in rs}))} | {','.join(sorted({r['source'] for r in rs}))} |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--store", default=str(STORE))
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("import-c13")
    r = sub.add_parser("run")
    r.add_argument("--instance", nargs="+", required=True, help="NAME=PATH, PATH relative to the repository")
    r.add_argument("--seeds", type=int, default=30)
    r.add_argument("--seed-start", type=int, default=1)
    r.add_argument("--jobs", type=int, default=4)
    r.add_argument("--timeout", type=float, default=1800)
    r.add_argument("--binary", default=str(g.DEFAULT_BINARY))
    r.add_argument("--dry-run", action="store_true")
    sub.add_parser("show")
    a = ap.parse_args(argv[1:])
    return {"import-c13": do_import_c13, "run": do_run, "show": do_show}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
