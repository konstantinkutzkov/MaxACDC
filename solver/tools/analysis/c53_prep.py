#!/usr/bin/env python3
"""C53, step 1 (27 Nov): the preprocessing measured step by step, stopped when the search starts
(notes/c53_design.md, step 1).

    python3 -I tools/analysis/c53_prep.py run [--jobs 6] [--detach]
    python3 -I tools/analysis/c53_prep.py report [--detail <hash or name>]

The user, 27 Nov: "yes" (step 1: the accounting and the measuring run). The release build
maxacdc/code/simp/maxacdc_release with -acdc-prep-only, which prints the line `c prep {...}` (each step's CPU time,
MaxCDCL's work counters, the clauses, literals, variables, fixed and eliminated variables, soft literals and derived
cost before and after it) and stops when the search starts. Three configurations: MaxCDCL (`base`, no switches),
MaxACDC at the current place (`current`, the default switches) and at C52's new place (`after`, with
-acdc-encode-after). The instances: C52's 12 (tools/analysis/c52_runs.py) and those whose search started after 2 s or
more at the current place in C39's observe runs (results/c39_features.csv, search_start_cpu; 58, with C39's identity
instance iam-privilege-escalation-repair). The default seed; six at a time, the large ones (at least 1 GiB after 3 s
or a text of 40 MiB in the census's encoder check, or one of C52's large ones) at most two at a time. Rows in
results/c53_prep.csv; outputs in results/raw/c53_prep/out/ (not committed). Step 2 (27 Nov) adds `loop` (the default
switches with -acdc-preprocess, the first loop) and `mloop` (MaxCDCL with the loop's rules alone).
"""
import argparse
import csv
import json
import re
import subprocess
import sys
import threading
import time
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c35_enccheck as E  # noqa: E402
import c49_runs as R  # noqa: E402
import c52_runs as K  # noqa: E402

RES = D.RES
OUT = RES / "c53_prep.csv"
RAW = RES / "raw" / "c53_prep"
BIN = D.SOLVER / "maxacdc" / "code" / "simp" / "maxacdc_release"
LIMIT = 600
CONFIGS = {"base": ["-acdc-prep-only"], "current": list(E.DEFAULT) + ["-acdc-prep-only"],
           "after": list(E.DEFAULT) + ["-acdc-encode-after", "-acdc-prep-only"],
           # C53, step 2 (27 Nov): the first loop, with MaxACDC's default switches and with MaxCDCL alone
           "loop": list(E.DEFAULT) + ["-acdc-preprocess", "-acdc-prep-only"],
           "mloop": ["-acdc-preprocess", "-acdc-prep-only"]}
FIELDS = ["family", "name", "file", "config", "binary_sha", "status", "user", "rss", "prep", "started", "ended"]
IAM = "data/mse/collection/files/a22a1df86b77216b2772ae1a16220b7f.wcnf.xz"


def stem(f):
    return Path(f).name.split(".wcnf")[0]


def instances():
    out, seen = [], set()
    for fam, f, _, _, big in K.INSTANCES:
        out.append(dict(family=fam, file=f, big=big))
        seen.add(f)
    enc = {r["file"]: r for r in csv.DictReader(open(RES / "c49_sample_enc.csv"))}
    for r in csv.DictReader(open(RES / "c39_features.csv")):
        f = r["file"]
        if f in seen or not r.get("search_start_cpu") or float(r["search_start_cpu"]) < 2.0:
            continue
        if f == "?":
            f, fam = IAM, "iam-privilege-escalation-repair"
        else:
            fam = r["family"]
        if f in seen:
            continue
        e = enc.get(f, {})
        big = int(e.get("rss") or 0) >= 2**30 or int(e.get("text_bytes") or 0) >= 40 * 2**20 or float(
            r["search_start_cpu"]) >= 40
        out.append(dict(family=fam, file=f, big=big))
        seen.add(f)
    return out


def load():
    return list(csv.DictReader(open(OUT))) if OUT.exists() else []


def do_run(a):
    if a.detach:
        RAW.mkdir(parents=True, exist_ok=True)
        p = subprocess.Popen([sys.executable, "-I", str(Path(__file__).resolve()), "run", "--jobs", str(a.jobs)],
                             stdout=open(RAW / "run.log", "a"), stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                             start_new_session=True, cwd=str(D.SOLVER))
        subprocess.Popen(["caffeinate", "-i", "-s", "-w", str(p.pid)], stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        (RAW / "run.pid").write_text(str(p.pid))
        print(f"started, pid {p.pid}, log {RAW / 'run.log'}")
        return 0
    done = {(r["file"], r["config"]) for r in load()}
    jobs = [(i, c) for i in instances() for c in CONFIGS if (i["file"], c) not in done]
    bigs, rest = [j for j in jobs if j[0]["big"]], [j for j in jobs if not j[0]["big"]]
    order = []
    while bigs or rest:
        order += bigs[:2] + rest[:max(a.jobs - 2, 1)]
        bigs, rest = bigs[2:], rest[max(a.jobs - 2, 1):]
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    sha = D.sha(BIN)
    lock, big = threading.Lock(), threading.BoundedSemaphore(2)

    def one(j):
        i, cfg = j
        started = time.strftime("%Y-%m-%d %H:%M:%S")
        tag = f"{stem(i['file'])}.{cfg}"
        path, tmp = R.materialize(i["file"], f"c53prep_{tag}")
        try:
            row = R.run_one(BIN, path, CONFIGS[cfg], LIMIT, RAW / "out" / f"{tag}.txt")
        finally:
            if tmp:
                path.unlink(missing_ok=True)
        text = (RAW / "out" / f"{tag}.txt").read_text(errors="replace")
        m = re.findall(r"^c prep (\{.*\})", text, re.M)
        row.update(family=i["family"], name=stem(i["file"]), file=i["file"], config=cfg, binary_sha=sha,
                   prep=m[-1] if m else "", started=started, ended=time.strftime("%Y-%m-%d %H:%M:%S"))
        with lock:
            D.append(OUT, [row], FIELDS)
        tot = json.loads(m[-1])["total"] if m else None
        print(f"  {i['family'][:24]:24s} {stem(i['file'])[:12]:12s} {cfg:7s} preprocessing {tot} s "
              f"({time.strftime('%H:%M:%S')})", flush=True)

    def job(j):
        if j[0]["big"]:
            with big:
                return one(j)
        return one(j)

    P.wait_for_load(4.0)
    print(f"{len(order)} runs, {BIN.name} {sha}, {a.jobs} at a time ({time.strftime('%Y-%m-%d %H:%M:%S')})", flush=True)
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        list(ex.map(job, order))
    print(f"ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return do_report(a)


def steps_of(r):
    return json.loads(r["prep"])["steps"] if r.get("prep") else []


def do_report(a):
    rows = load()
    by = defaultdict(dict)
    for r in rows:
        if r["prep"]:
            by[r["file"]][r["config"]] = r
    if getattr(a, "detail", None):
        for f, d in by.items():
            if a.detail in f:
                for cfg in CONFIGS:
                    if cfg in d:
                        print(f"== {d[cfg]['family']} {stem(f)[:12]} {cfg}: total {json.loads(d[cfg]['prep'])['total']:.2f} s")
                        for s in steps_of(d[cfg]):
                            print(f"   {s['step']:20s} {s['cpu']:8.2f} s  clauses {s['clauses'][0]:>9} -> {s['clauses'][1]:>9}"
                                  f"  literals {s['lits'][0]:>10} -> {s['lits'][1]:>10}  fixed {s['fixed'][1]:>7}"
                                  f"  eliminated {s['elim'][1]:>7}  soft {s['soft'][0]:>8} -> {s['soft'][1]:>8}")
        return 0
    # per step, over all instances: CPU and literals removed, by configuration
    tot = {c: defaultdict(float) for c in CONFIGS}
    gain = {c: defaultdict(int) for c in CONFIGS}
    for f, d in by.items():
        for cfg, r in d.items():
            for s in steps_of(r):
                tot[cfg][s["step"]] += s["cpu"]
                gain[cfg][s["step"]] += s["lits"][0] - s["lits"][1]
    print("CPU seconds per step, summed over the instances (literal occurrences removed, millions):")
    names = []
    for c in CONFIGS:
        for n in tot[c]:
            if n not in names:
                names.append(n)
    print("| step | " + " | ".join(CONFIGS) + " |")
    print("|---|" + "---:|" * len(CONFIGS))
    for n in names:
        print(f"| {n} | " + " | ".join(f"{tot[c][n]:.1f} ({gain[c][n] / 1e6:.2f})" for c in CONFIGS) + " |")
    print("| total | " + " | ".join(f"{sum(tot[c].values()):.1f}" for c in CONFIGS) + " |")
    print()
    print("Per instance, the preprocessing's CPU seconds (its most expensive step):")
    print("| instance | " + " | ".join(CONFIGS) + " |")
    print("|---|" + "---|" * len(CONFIGS))
    for f, d in sorted(by.items(), key=lambda x: -max(json.loads(r["prep"])["total"] for r in x[1].values())):
        cells = []
        for c in CONFIGS:
            if c not in d:
                cells.append("-")
                continue
            st = steps_of(d[c])
            top = max(st, key=lambda s: s["cpu"]) if st else None
            cells.append(f"{json.loads(d[c]['prep'])['total']:.1f} ({top['step']} {top['cpu']:.1f})" if top else "-")
        fam = next(iter(d.values()))["family"]
        print(f"| {fam[:24]} {stem(f)[:10]} | " + " | ".join(cells) + " |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("--jobs", type=int, default=6)
    r.add_argument("--detach", action="store_true")
    rp = sub.add_parser("report")
    rp.add_argument("--detail", default=None)
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
