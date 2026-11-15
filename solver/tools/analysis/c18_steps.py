#!/usr/bin/env python3
"""C18, steps 6 to 9 (solver/PLAN.md): the measurement of each optimization from the pilot.

    python3 tools/analysis/c18_steps.py run --step N [--group panel new] [--jobs 6] [--binary PATH]
    python3 tools/analysis/c18_steps.py report --step N

N is 6, 7, 7a, 7b, 8 or 9.

Our solver with -acdc-encode, built with step N, on the instances of the pilot (tools/analysis/c18_grid.py): the
Max 2-SAT panel, seeds 1 to 10, a CPU limit of 1,800 s; and the 788 new instances (the C17 sample, maxcut, ramsey),
seed 1, a CPU limit of 60 s. The runs are made as in the pilot (the solver stops itself at -cpu-lim; /usr/bin/time -l
gives the instructions retired). The "before" is the step before N (PREV): for step 6 the pilot's -acdc-encode rows
(results/c18_grid.csv), else results/c18_step<PREV[N]>.csv. MaxCDCL is read from the store (results/maxcdcl_baseline.csv)
and, for its timeouts at 60 s, from the pilot's CSV: it is not run again. The binary is copied to
results/raw/c18_step<N>/maxacdc before the runs, and each row keeps its hash; the complete stdout of every run is kept
in results/raw/c18_step<N>/out/. Rows go to results/c18_step<N>.csv; the run is resumable.

Step 6 (15 Nov): the auxiliary variables are not decision variables; when nothing else is left to decide, they are
decided with the value of their role. Step 7 (15 Nov): our clauses longer than 7 literals are not candidates of
MaxCDCL's subsumption. Step 7a (15 Nov): our auxiliary variables are not candidates of MaxCDCL's elimination. Step
7b (15 Nov): the encoder writes out every auxiliary variable that MaxCDCL's elimination would remove; measured
together with 7a. Step 7c (15 Nov): the encoder's rounds of simplification before writing (units of the fixed kind,
escapes refuted by unit propagation left out); measured with 7a and 7b. Both are compared with step 7.
"""
import argparse
import csv
import hashlib
import json
import math
import os
import re
import shutil
import signal
import statistics as st
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c18_grid as G  # noqa: E402

g, mb = G.g, G.mb
SOLVER, REPO = G.SOLVER, G.REPO
CSV = RAW = None  # set by set_step()
COMP_KEYS = ["comp_decisions", "comp_conflicts", "comp_missed", "sbsm_skipped", "elim_skipped", "inline_esc",
             "inline_chain", "inline_term", "inline_counter", "rounds", "esc_tests", "esc_dead", "esc_units", "time"]
STEPS = ["6", "7", "7a", "7b", "7c", "8", "9"]
PREV = {"7": "6", "7a": "7", "7b": "7", "7c": "7", "8": "7c", "9": "8"}  # the "before" of each step; step 6's is the pilot;
# 7b is 7a and 7b together, compared with step 7 (the user, 15 Nov: "Why not a) and b) together???")


def set_step(n):
    global CSV, RAW
    CSV = SOLVER / "results" / f"c18_step{n}.csv"
    RAW = SOLVER / "results" / "raw" / f"c18_step{n}"


def before_rows(n):
    """The rows of the step before n (for step 6, the pilot's -acdc-encode rows), keyed by (instance, seed)."""
    panel = {name for _, name, _ in G.panel_instances()}
    if n == "6":
        return {(r["instance"], int(r["seed"])): r for r in g.read_rows(G.CSV) if r["config"] == "encode" and
                (r["group"] == "new" or (r["group"] == "panel" and r["instance"] in panel and int(r["seed"]) <= 10))}
    prev = SOLVER / "results" / f"c18_step{PREV[n]}.csv"
    return {(r["instance"], int(r["seed"])): r for r in g.read_rows(prev)}
ENC_KEYS = G.ENC_KEYS + COMP_KEYS
COLUMNS = ["group", "family", "instance", "config", "seed", "status", "exit_code", "best", "instructions", "real",
           "user", "conflicts", "decisions", "propagations", "rss", "vars", "hard", "soft"] + \
          [f"enc_{k}" for k in ENC_KEYS] + ["binary_sha", "commit"]


def out_name(instance, seed):
    return re.sub(r"[^A-Za-z0-9_.-]", "_", instance) + f".s{seed}.out"


def run_one(binary, group, family, path, seed, limit, name):
    """One run, as c18_grid.run_one, keeping the complete stdout."""
    cmd = ["/usr/bin/time", "-l", str(binary), "-acdc-encode", f"-rnd-seed={seed}", f"-cpu-lim={limit}",
           str(REPO / path)]
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, start_new_session=True)
    try:
        stdout, stderr = proc.communicate(timeout=2 * limit + 60)
    except subprocess.TimeoutExpired:
        os.killpg(proc.pid, signal.SIGTERM)
        try:
            stdout, stderr = proc.communicate(timeout=30)
        except subprocess.TimeoutExpired:
            os.killpg(proc.pid, signal.SIGKILL)
            stdout, stderr = proc.communicate()
    (RAW / "out" / out_name(name, seed)).write_text(stdout)
    row = g.parse_run(stdout, stderr)
    row["exit_code"] = proc.returncode
    best = re.findall(r"^o (\d+)", stdout, re.M)
    row["best"] = int(best[-1]) if best else ""
    if row.get("status") == "ok" and proc.returncode != 30:
        row["status"] = f"exit{proc.returncode}"
    elif row.get("status") == "no answer" and "INTERRUPTED" in stdout:
        row["status"] = "timeout"
    j = re.findall(r"^c acdc-encode (\{.*\})", stdout, re.M)
    enc = json.loads(j[-1]) if j else {}
    for k in ENC_KEYS:
        row[f"enc_{k}"] = enc.get(k, "")
    row.update(group=group, family=family, instance=name, config="encode", seed=seed)
    row["vars"], row["hard"], row["soft"] = G.header_counts(REPO / path)
    return row


def do_run(a):
    RAW.mkdir(parents=True, exist_ok=True)
    (RAW / "out").mkdir(exist_ok=True)
    frozen = RAW / "maxacdc"
    src = Path(a.binary)
    sha = hashlib.sha256(src.read_bytes()).hexdigest()[:12]
    if frozen.exists() and hashlib.sha256(frozen.read_bytes()).hexdigest()[:12] != sha:
        sys.exit(f"{frozen} holds another binary; this measurement belongs to one binary")
    if not frozen.exists():
        shutil.copy2(src, frozen)
    commit = subprocess.run(["git", "rev-parse", "--short", "HEAD"], capture_output=True, text=True,
                            cwd=SOLVER).stdout.strip()
    done = {(r["instance"], r["seed"]) for r in g.read_rows(CSV)}
    jobs = []
    if "panel" in a.group:
        for _, name, path in G.panel_instances():
            for s in range(1, 11):
                jobs.append(("panel", "panel", path, s, 1800, name))
    if "new" in a.group:
        for _, fam, path in G.new_instances():
            jobs.append(("new", fam, path, 1, 60, path))
    jobs = [j for j in jobs if (j[5], str(j[3])) not in done]
    print(f"{len(jobs)} runs to make (binary {sha}, frozen copy {frozen})", flush=True)
    new_file = not CSV.exists()
    fh = open(CSV, "a", newline="")
    w = csv.DictWriter(fh, fieldnames=COLUMNS, extrasaction="ignore")
    if new_file:
        w.writeheader()
    t0 = time.time()

    def task(j):
        grp, fam, path, s, lim, name = j
        row = run_one(frozen, grp, fam, path, s, lim, name)
        row["binary_sha"], row["commit"] = sha, commit
        return row

    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for k, row in enumerate(ex.map(task, jobs), 1):
            w.writerow(row)
            fh.flush()
            if k % 25 == 0 or k == len(jobs):
                print(f"  {k}/{len(jobs)} runs, {time.time() - t0:.0f} s", flush=True)
    fh.close()
    return 0


def geo(xs):
    xs = [x for x in xs if x > 0]
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")


def fmt(x, nd=2):
    return "-" if x != x else f"{x:.{nd}f}"


def do_report(a):
    after = g.read_rows(CSV)
    pilot = g.read_rows(G.CSV)
    store = mb.load()
    for r in pilot:  # MaxCDCL's timeouts at 60 s are in the pilot's CSV only
        if r["group"] == "new" and r["config"] == "plain" and (r["instance"], 1) not in store:
            store[(r["instance"], 1)] = dict(r, optimum=r["best"])
    panel = {name for _, name, _ in G.panel_instances()}
    before = before_rows(a.step)
    aft = {(r["instance"], int(r["seed"])): r for r in after}
    shas = sorted({r["binary_sha"] for r in after})
    bshas = sorted({r["binary_sha"] for r in before.values()})
    print(f"step {a.step}: rows {len(after)} after (binary {', '.join(shas)}), {len(before)} before "
          f"(step {PREV.get(a.step, 'the pilot')}, binary {', '.join(bshas)})\n")

    def ok(r):
        return r is not None and r["status"] == "ok"

    def ratio(r, m, k="instructions"):
        return max(1.0, float(r[k] or 0)) / max(1.0, float(m[k] or 0))

    # (a) the panel
    print(f"(a) The Max 2-SAT panel: our instructions as a ratio to MaxCDCL's, before and after step {a.step} (geometric mean "
          "over seeds 1 to 10; MaxCDCL from the store)\n")
    print("| instance | before | after | conflicts, before / MaxCDCL | conflicts, after / MaxCDCL | solved after |")
    print("|---|---:|---:|---:|---:|---:|")
    tot = {"b": [], "a": []}
    for name in sorted(panel):
        b, aa, cb, ca_, n = [], [], [], [], 0
        for s in range(1, 11):
            m, rb, ra = store.get((name, s)), before.get((name, s)), aft.get((name, s))
            if not ok(m):
                continue
            if ok(rb):
                b.append(ratio(rb, m))
                cb.append(ratio(rb, m, "conflicts"))
            if ok(ra):
                n += 1
                aa.append(ratio(ra, m))
                ca_.append(ratio(ra, m, "conflicts"))
        tot["b"] += b
        tot["a"] += aa
        print(f"| {name} | {fmt(geo(b))} | {fmt(geo(aa))} | {fmt(geo(cb))} | {fmt(geo(ca_))} | {n}/10 |")
    print(f"| all | {fmt(geo(tot['b']))} | {fmt(geo(tot['a']))} | | | |")

    news = [r for r in after if r["group"] == "new"]
    fams = []
    for r in G.new_instances():
        if r[1] not in fams:
            fams.append(r[1])
    by_fam = {f: [r for r in news if r["family"] == f] for f in fams}

    # (b) solved within 60 s
    print("\n(b) The new instances, 60 s of CPU: instances solved\n")
    print("| family | instances | MaxCDCL | ours before | ours after | after, not before | before, not after |")
    print("|---|---:|---:|---:|---:|---:|---:|")
    tt = [0] * 6
    for f in fams:
        rs = by_fam[f]
        n = len(rs)
        m_ = sum(ok(store.get((r["instance"], 1))) for r in rs)
        b_ = sum(ok(before.get((r["instance"], 1))) for r in rs)
        a_ = sum(ok(r) for r in rs)
        gain = sum(ok(r) and not ok(before.get((r["instance"], 1))) for r in rs)
        loss = sum(not ok(r) and ok(before.get((r["instance"], 1))) for r in rs)
        cells = [n, m_, b_, a_, gain, loss]
        tt = [x + y for x, y in zip(tt, cells)]
        print(f"| {f} | " + " | ".join(str(x) for x in cells) + " |")
    print("| all | " + " | ".join(str(x) for x in tt) + " |")

    # (c) the headline: instances MaxCDCL needs at least 1 s for, solved by MaxCDCL and by ours before and after
    print("\n(c) Our solver against MaxCDCL on the instances MaxCDCL needs at least 1 s of CPU for, solved by MaxCDCL "
          "and by ours before and after (geometric means of the ratios to MaxCDCL)\n")
    print("| family | instances | instructions, before | instructions, after | conflicts, before | conflicts, after | "
          "per conflict, before | per conflict, after |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|")
    allb, alla = [], []
    for f in fams:
        ib, ia, cb, ca_ = [], [], [], []
        for r in by_fam[f]:
            m, rb = store.get((r["instance"], 1)), before.get((r["instance"], 1))
            if not (ok(m) and ok(rb) and ok(r)) or float(m["user"] or 0) < 1.0:
                continue
            ib.append(ratio(rb, m))
            ia.append(ratio(r, m))
            cb.append(ratio(rb, m, "conflicts"))
            ca_.append(ratio(r, m, "conflicts"))
        allb += ib
        alla += ia
        pb = [x / y for x, y in zip(ib, cb)]
        pa = [x / y for x, y in zip(ia, ca_)]
        if ib:
            print(f"| {f} | {len(ib)} | {fmt(geo(ib))} | {fmt(geo(ia))} | {fmt(geo(cb))} | {fmt(geo(ca_))} | "
                  f"{fmt(geo(pb))} | {fmt(geo(pa))} |")
    print(f"| all | {len(allb)} | {fmt(geo(allb))} | {fmt(geo(alla))} | | | | |")

    # (c2) the start-up side: instances MaxCDCL solves in under 1 s
    print("\n(c2) The instances MaxCDCL solves in under 1 s, solved by all three: median CPU seconds\n")
    print("| family | instances | MaxCDCL | ours before | ours after |")
    print("|---|---:|---:|---:|---:|")
    for f in fams:
        tri = []
        for r in by_fam[f]:
            m, rb = store.get((r["instance"], 1)), before.get((r["instance"], 1))
            if ok(m) and ok(rb) and ok(r) and float(m["user"] or 0) < 1.0:
                tri.append((float(m["user"] or 0), float(rb["user"] or 0), float(r["user"] or 0)))
        if tri:
            med = [st.median(t[i] for t in tri) for i in range(3)]
            print(f"| {f} | {len(tri)} | {med[0]:.2f} | {med[1]:.2f} | {med[2]:.2f} |")

    # (d) the counters of the last phase
    print("\n(d) The last phase of decisions (sums over the runs of the new instances)\n")
    print("| family | runs | with auxiliary variables | auxiliary variables | last-phase decisions | conflicts there | "
          "missed by the cursor | subsumption checks skipped |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|")

    def num(r, k):
        try:
            return int(float(r.get(k) or 0))
        except ValueError:
            return 0
    for f in fams:
        rs = by_fam[f]
        print(f"| {f} | {len(rs)} | {sum(num(r, 'enc_aux') > 0 for r in rs)} | {sum(num(r, 'enc_aux') for r in rs)} | "
              f"{sum(num(r, 'enc_comp_decisions') for r in rs)} | {sum(num(r, 'enc_comp_conflicts') for r in rs)} | "
              f"{sum(num(r, 'enc_comp_missed') for r in rs)} | {sum(num(r, 'enc_sbsm_skipped') for r in rs)} |")
    pr = [r for r in after if r["group"] == "panel"]
    print(f"| panel (runs) | {len(pr)} | {sum(num(r, 'enc_aux') > 0 for r in pr)} | "
          f"{sum(num(r, 'enc_aux') for r in pr)} | {sum(num(r, 'enc_comp_decisions') for r in pr)} | "
          f"{sum(num(r, 'enc_comp_conflicts') for r in pr)} | {sum(num(r, 'enc_comp_missed') for r in pr)} | "
          f"{sum(num(r, 'enc_sbsm_skipped') for r in pr)} |")

    # (d2) steps 7a and 7b
    print("\n(d2) Steps 7a and 7b: our auxiliary variables in MaxCDCL, kept out of its elimination (candidate slots "
          "skipped, summed over its calls), and written out by the encoder (sums over the runs of the new instances)\n")
    print("| family | auxiliary variables | slots skipped | written out: escapes | chain links | terms | counter | "
          "rounds > 1 | units set | escapes left out | units from escapes |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|")
    for f in fams + ["panel"]:
        rs = by_fam[f] if f != "panel" else pr
        print(f"| {f} | {sum(num(r, 'enc_aux') for r in rs)} | {sum(num(r, 'enc_elim_skipped') for r in rs)} | "
              f"{sum(num(r, 'enc_inline_esc') for r in rs)} | {sum(num(r, 'enc_inline_chain') for r in rs)} | "
              f"{sum(num(r, 'enc_inline_term') for r in rs)} | {sum(num(r, 'enc_inline_counter') for r in rs)} | "
              f"{sum(num(r, 'enc_rounds') > 1 for r in rs)} | {sum(num(r, 'enc_units') for r in rs)} | "
              f"{sum(num(r, 'enc_esc_dead') for r in rs)} | {sum(num(r, 'enc_esc_units') for r in rs)} |")

    # (e) the direct check
    print("\n(e) max-realizability: conflicts and CPU seconds\n")
    print("| instance | MaxCDCL | before | after |")
    print("|---|---|---|---|")
    for r in by_fam.get("max-realizability", []):
        m, rb = store.get((r["instance"], 1)), before.get((r["instance"], 1))

        def cell(x):
            return f"{x['conflicts']} conflicts, {float(x['user'] or 0):.2f} s ({x['status']})" if x else "-"
        print(f"| {r['instance'].split('/')[-1]} | {cell(m)} | {cell(rb)} | {cell(r)} |")

    # (f) checks
    bad = [r for r in after if r["status"] not in ("ok", "timeout", "unsat")]
    wrong = [r["instance"] for r in after if ok(r) and ok(store.get((r["instance"], int(r["seed"]))))
             and str(r["best"]) != str(store[(r["instance"], int(r["seed"]))]["optimum"])]
    print(f"\nruns with another status: {len(bad)} {sorted({r['status'] for r in bad})}; "
          f"optima that differ from MaxCDCL's: {len(wrong)} {wrong[:5]}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("run")
    p.add_argument("--group", nargs="*", default=["panel", "new"], choices=["panel", "new"])
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--binary", default=str(g.DEFAULT_BINARY))
    p.add_argument("--step", required=True, choices=STEPS)
    q = sub.add_parser("report")
    q.add_argument("--step", required=True, choices=STEPS)
    a = ap.parse_args(argv[1:])
    set_step(a.step)
    return {"run": do_run, "report": do_report}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
