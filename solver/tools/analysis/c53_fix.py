#!/usr/bin/env python3
"""C53, steps 2b and 2c (28 Nov): the preprocessing loop with our constraints, on circuit-debugging a2bc02ec50, the
focus instance until it gives good results (the user, 28 Nov: "Let us first focus only on circuit-debugging", then
"work towards the goal to obtain maximum simplification").

    python3 -I tools/analysis/c53_fix.py prep  --tag T [--configs a,b,...] [--jobs 3]
    python3 -I tools/analysis/c53_fix.py timed --tag T [--configs a,b,...] [--seeds d,1,2] [--jobs 3]
    python3 -I tools/analysis/c53_fix.py report [--tag T]

prep: the preprocessing alone (-acdc-prep-only), its `c prep {...}` line kept. timed: the whole solve with the limit
of C52's runs (300 s), the model checked by c49_runs.run_one, the seeds as C52's (d: MaxCDCL's default seed, no
-rnd-seed). Configurations: base (MaxCDCL), current (the default switches: our constraints at the current place),
mloop (MaxCDCL with the loop), p0, p1, p2 (the default switches with the loop; our clauses written at once, written
after the loop on the final formula, held back and released after the loop). The release build
maxacdc/code/simp/maxacdc_release, or with --debug the checking build maxacdc/code/simp/maxacdc. A tag names a batch;
a tag already in results/c53_fix.csv is refused, so no row or output is written twice under one name. Rows in
results/c53_fix.csv; outputs in results/raw/c53_fix/<tag>/ (not committed).
"""
import argparse
import csv
import json
import re
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
from solver_input import original_input_flags  # noqa: E402
import c19_progress as P  # noqa: E402
import c49_runs as R  # noqa: E402

RES = D.RES
OUT = RES / "c53_fix.csv"
RAW = RES / "raw" / "c53_fix"
FILE = "data/mse/collection/files/a2bc02ec50e92e85b7218f2afe7fd2b7.wcnf.xz"
LIMIT = 300
DEF = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay", "-acdc-order-degree=-1",
       "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2"]
CONFIGS = {"base": [], "current": DEF, "mloop": ["-acdc-preprocess"],
           "p0": DEF + ["-acdc-preprocess", "-acdc-prep-clauses=0"],
           "p1": DEF + ["-acdc-preprocess", "-acdc-prep-clauses=1"],
           "p2": DEF + ["-acdc-preprocess", "-acdc-prep-clauses=2"],
           # the loop's runs of the encoder without the long escapes' tests (-no-acdc-prep-esc-long)
           "p0n": DEF + ["-acdc-preprocess", "-acdc-prep-clauses=0", "-no-acdc-prep-esc-long"],
           "p1n": DEF + ["-acdc-preprocess", "-acdc-prep-clauses=1", "-no-acdc-prep-esc-long"],
           "p2n": DEF + ["-acdc-preprocess", "-acdc-prep-clauses=2", "-no-acdc-prep-esc-long"],
           # parts of the loop alone (-acdc-prep-plain): the complete shortening with MaxCDCL's elimination (V), the
           # loop's elimination with MaxCDCL's shortening (E); neither runs the encoder again nor probes
           "p0V": DEF + ["-acdc-preprocess", "-acdc-prep-clauses=0", "-no-acdc-prep-esc-long", "-acdc-prep-plain=13"],
           "p0E": DEF + ["-acdc-preprocess", "-acdc-prep-clauses=0", "-no-acdc-prep-esc-long", "-acdc-prep-plain=14"],
           # V with our clauses left unshortened (16), and the whole loop with them unshortened
           "p0Vo": DEF + ["-acdc-preprocess", "-acdc-prep-clauses=0", "-no-acdc-prep-esc-long", "-acdc-prep-plain=29"],
           "p0o": DEF + ["-acdc-preprocess", "-acdc-prep-clauses=0", "-no-acdc-prep-esc-long", "-acdc-prep-plain=16"]}
FIELDS = ["tag", "mode", "config", "seed", "binary_sha", "status", "user", "real", "rss", "conflicts", "optimum",
          "prep", "started", "ended"]


def config_flags(binary, name):
    if name in ("base", "mloop"):
        return original_input_flags(binary) + CONFIGS[name]
    return list(CONFIGS[name])


def load():
    return list(csv.DictReader(open(OUT))) if OUT.exists() else []


def optimum_of(text):
    m = re.findall(r"^o (\d+)", text, re.M)
    return m[-1] if m and re.search(r"^s OPTIMUM FOUND", text, re.M) else ""


def do_run(a, mode):
    if any(r["tag"] == a.tag for r in load()) or (RAW / a.tag).exists():
        print(f"tag {a.tag} is already used; choose another")
        return 1
    binary = D.SOLVER / "maxacdc" / "code" / "simp" / ("maxacdc" if a.debug else "maxacdc_release")
    sha = D.sha(binary)
    cfgs = a.configs.split(",")
    seeds = a.seeds.split(",") if mode == "timed" else ["d"]
    jobs = [(c, s) for c in cfgs for s in seeds]
    (RAW / a.tag).mkdir(parents=True)
    path, tmp = R.materialize(FILE, f"c53fix_{a.tag}")
    lock = threading.Lock()

    def one(j):
        cfg, sd = j
        flags = config_flags(binary, cfg) + ([] if sd == "d" else [f"-rnd-seed={sd}"])
        if mode == "prep":
            flags = flags + ["-acdc-prep-only"]
        started = time.strftime("%Y-%m-%d %H:%M:%S")
        out = RAW / a.tag / f"{cfg}.{sd}.txt"
        row = R.run_one(binary, path, flags, a.limit if mode == "timed" else 3600, out)
        text = out.read_text(errors="replace")
        m = re.findall(r"^c prep (\{.*\})", text, re.M)
        row = dict(tag=a.tag, mode=mode, config=cfg, seed=sd, binary_sha=sha, status=row.get("status", ""),
                   user=row.get("user", ""), real=row.get("real", ""), rss=row.get("rss", ""),
                   conflicts=row.get("conflicts", ""), optimum=optimum_of(text), prep=m[-1] if m else "",
                   started=started, ended=time.strftime("%Y-%m-%d %H:%M:%S"))
        with lock:
            D.append(OUT, [row], FIELDS)
        print(f"  {cfg:8s} seed {sd} {row['status']:8s} user {row['user']} opt {row['optimum']} "
              f"({time.strftime('%H:%M:%S')})", flush=True)

    P.wait_for_load(4.0)
    print(f"{len(jobs)} runs ({mode}), {binary.name} {sha}, {a.jobs} at a time ({time.strftime('%H:%M:%S')})",
          flush=True)
    try:
        with ThreadPoolExecutor(max_workers=a.jobs) as ex:
            list(ex.map(one, jobs))
    finally:
        if tmp:
            path.unlink(missing_ok=True)
    return do_report(a)


def do_report(a):
    rows = [r for r in load() if not a.tag or r["tag"] == a.tag]
    for r in rows:
        if r["mode"] == "prep" and r["prep"]:
            p = json.loads(r["prep"])
            last = p["steps"][-1]
            print(f"{r['tag']} {r['config']:8s} prep {p['total']:7.1f} s  fixed {last['fixed'][1]:>8}  eliminated "
                  f"{last['elim'][1]:>7}  soft {last['soft'][1]:>8}  clauses {last['clauses'][1]:>9}  lits "
                  f"{last['lits'][1]:>9}  rss {int(r['rss'] or 0) / 2**20:.0f} MiB")
        elif r["mode"] == "timed":
            print(f"{r['tag']} {r['config']:8s} seed {r['seed']} {r['status']:8s} user {r['user']:>8} optimum "
                  f"{r['optimum']:>3} conflicts {r['conflicts']:>8} rss {int(float(r['rss'] or 0)) / 2**20:.0f} MiB")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    for c in ("prep", "timed"):
        p = sub.add_parser(c)
        p.add_argument("--tag", required=True)
        p.add_argument("--configs", default="base,p0,p1,p2")
        p.add_argument("--seeds", default="d,1,2")
        p.add_argument("--jobs", type=int, default=3)
        p.add_argument("--debug", action="store_true")
        p.add_argument("--limit", type=int, default=LIMIT)
    rp = sub.add_parser("report")
    rp.add_argument("--tag", default="")
    a = ap.parse_args(argv[1:])
    if a.cmd in ("prep", "timed"):
        return do_run(a, a.cmd)
    if a.cmd == "report":
        return do_report(a)
    ap.print_help()
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
