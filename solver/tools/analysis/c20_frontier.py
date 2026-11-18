#!/usr/bin/env python3
"""C20 (17 Nov): larger instances of the classes where MaxACDC wins, run for up to an hour (solver/PLAN.md, C20).
Run in solver/:

    python3 -I tools/analysis/c20_frontier.py run --binary PATH [--limit 3600] [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c20_frontier.py report

The user (17 Nov): "Can we just find larger and structurally similar examples of instances on which we win?", then
"Let us start with an hour limit". On the progress set MaxACDC wins on three generated classes: reg4 (0.69 of
MaxCDCL's instructions over seeds 1 to 10), random_support (0.84) and sbm (0.88). Their generated instances that
MaxCDCL does not solve in its 3-minute runs (results/c19_maxcdcl.csv, seed 1; 14 instances) run here with MaxCDCL
(the fork without switches) and MaxACDC with its current settings (the configuration named "rule"), seed 1, with the
limit of the MaxSAT Evaluation's exact track (an hour of CPU). The largest instances go first, so that the runs most likely to need the hour start first; the two runs
of an instance are queued together, so that they meet about the same load. Rows go to results/<label>.csv (label
c20_frontier), the complete stdout of each run to results/raw/<label>/out/<config>/ (not committed) with a frozen copy
of the binary; a solved MaxCDCL run also goes to the store (results/maxcdcl_baseline.csv, source c20_frontier), and an
(instance, seed) the store already holds is not run again. --first N runs only the N largest instances (a trial under
another label).
"""
import argparse
import re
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
CLASSES = ("gen-maxcut-reg4", "gen-maxcut-sbm", "gen-random_support")
RULE = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=1", "-acdc-order-delay", "-acdc-order-degree=-1",
        "-acdc-gate-hard-only"]
CONFIGS = {"maxcdcl": [], "rule": RULE}
SEED = 1


def size(path):
    """The size in a generated instance's name (gen-maxcut-sbm-220_s1.mc.wcnf -> 220)."""
    return int(re.search(r"-(\d+)_s\d+\.", Path(path).name).group(1))


def family(path):
    name = Path(path).name
    return next(f for f in CLASSES if name.startswith(f + "-"))


def instances(rows):
    """The generated instances of the three classes whose MaxCDCL run with seed 1 in `rows` (results/c19_maxcdcl.csv)
    did not solve them, the largest first."""
    status = {r["instance"]: r["status"] for r in rows if int(r["seed"]) == SEED}
    out = []
    for fam in CLASSES:
        for n in D.GENERATED[fam][2]:
            for s in D.CAL_SEEDS:
                p = str(D.wcnf_of(D.gen_path(fam, n, s)).relative_to(D.REPO))
                if p in status and status[p] != "ok":
                    out.append(p)
    return sorted(out, key=lambda p: -size(p))


def jobs(insts, done, stored):
    """(config, path) of the runs still to make, the two of an instance one after the other."""
    return [(c, p) for p in insts for c in CONFIGS
            if (c, p) not in done and not (c == "maxcdcl" and (p, SEED) in stored)]


def found_at(row):
    """The wall-clock seconds at which the run printed its last better solution, or None."""
    return float(row["o_trace"].split()[-1].split(":")[0]) if row and row.get("o_trace") else None


def do_run(a):
    out_csv, raw = RES / f"{a.label}.csv", RES / "raw" / a.label
    (raw / "out").mkdir(parents=True, exist_ok=True)
    frozen = raw / "maxacdc"
    bsha = D.sha(a.binary)
    if frozen.exists() and D.sha(frozen) != bsha:
        sys.exit(f"{frozen} holds another binary; a label belongs to one binary")
    if not frozen.exists():
        shutil.copy2(a.binary, frozen)
    insts = instances(D.read(D.MAXCDCL_CSV))
    if a.first:
        insts = insts[:a.first]
    D.check_label(raw, dict(binary=bsha, limit=a.limit, seed=SEED, configs=CONFIGS, instances=insts))
    done = {(r["config"], r["instance"]) for r in D.read(out_csv)}
    todo = jobs(insts, done, D.stored_by_path())
    print(f"{len(todo)} runs on {len(insts)} instances ({bsha}), {a.limit} s of CPU each, {a.jobs} at a time",
          flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()

    def task(j):
        config, path = j
        sub = raw / "out" / config
        sub.mkdir(parents=True, exist_ok=True)
        row = D.run_one(frozen, path, CONFIGS[config], SEED, a.limit, sub)
        row.update(group="c20_frontier", family=family(path), instance=path, config=config, seed=SEED, limit=a.limit,
                   binary_sha=bsha, commit=cm)
        return row

    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        futures = [ex.submit(task, j) for j in todo]  # the pool starts them in this order
        for k, f in enumerate(as_completed(futures), 1):
            row = f.result()
            D.append(out_csv, [row], D.FIELDS)
            if row["config"] == "maxcdcl" and row["status"] == "ok" and (row["instance"], SEED) not in D.stored_by_path():
                srow = {f: row.get(f, "") for f in D.mb.FIELDS}
                srow.update(path=row["instance"], optimum=row["best"], source="c20_frontier")
                D.mb.append([srow])
            print(f"  {k}/{len(todo)} {row['config']:7s} {Path(row['instance']).name[:34]:34s} {row['status']:8s} "
                  f"{float(row['user'] or 0):7.1f} s, best {row['best'] or '-'}, {time.time() - t0:.0f} s in all",
                  flush=True)
    return 0


def cell(r):
    if r is None:
        return "not run"
    if r["status"] == "ok":
        return f"solved, {float(r['user']):.0f} s"
    return f"{r['status']}, best {r['best'] or 'none'}, lower bound {r['lb'] or '-'}"


def do_report(a):
    rows = {(r["config"], r["instance"]): r for r in D.read(RES / f"{a.label}.csv")}
    stored = D.stored_by_path()
    insts = sorted({p for _, p in rows}, key=lambda p: (CLASSES.index(family(p)), size(p), p))
    print("| instance | MaxCDCL | MaxACDC | instructions, MaxACDC / MaxCDCL | last better solution at (s), MaxCDCL / MaxACDC |")
    print("|---|---|---|---:|---|")
    solved = {c: 0 for c in CONFIGS}
    for p in insts:
        m = rows.get(("maxcdcl", p)) or (dict(stored[(p, SEED)], best=stored[(p, SEED)]["optimum"], o_trace="")
                                          if (p, SEED) in stored else None)
        r = rows.get(("rule", p))
        for c, x in (("maxcdcl", m), ("rule", r)):
            solved[c] += x is not None and x["status"] == "ok"
        both = m is not None and r is not None and m["status"] == r["status"] == "ok"
        ratio = f"{float(r['instructions']) / float(m['instructions']):.2f}" if both else "-"
        at = " / ".join(f"{t:.0f}" if t is not None else "-" for t in (found_at(m), found_at(r)))
        print(f"| {Path(p).name.split('.')[0]} | {cell(m)} | {cell(r)} | {ratio} | {at} |")
    print(f"\nsolved: MaxCDCL {solved['maxcdcl']}, MaxACDC {solved['rule']}, of {len(insts)}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("run")
    p.add_argument("--binary", required=True)
    p.add_argument("--label", default="c20_frontier")
    p.add_argument("--limit", type=int, default=3600)
    p.add_argument("--first", type=int, help="only the N largest instances (a trial)")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    p = sub.add_parser("report")
    p.add_argument("--label", default="c20_frontier")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
