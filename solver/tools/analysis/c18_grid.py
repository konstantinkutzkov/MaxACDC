#!/usr/bin/env python3
"""The pilot of C17 and C18 (solver/PLAN.md, C18, step 3, "The measurement"): our solver with -acdc-encode against
MaxCDCL, with the check as the reference on the Max 2-SAT panel.

    python3 tools/analysis/c18_grid.py run [--group panel new] [--jobs 6] [--limit N] [--binary PATH]
    python3 tools/analysis/c18_grid.py report

Groups and configurations (the fork, maxacdc/code/simp/maxacdc):
    panel   the 12 instances of the MaxCDCL store (results/maxcdcl_baseline.csv), seeds 1 to 10:
            encode (-acdc-encode) and check (-acdc-fixed); MaxCDCL is read from the store;
            a CPU limit of 1,800 s.
    new     the C17 sample (513), the MaxSAT Lib families maxcut (227) and ramsey (48), seed 1, a CPU limit of 60 s:
            plain (MaxCDCL on the original input) and encode. MaxCDCL runs only where the store has no row for the instance
            and seed; its solved runs go into the store (results/maxcdcl_baseline.csv), named by their path, and
            its timeouts, which depend on the limit, stay in this grid's CSV.
The solver stops itself at the CPU limit (-cpu-lim): it prints its statistics, and its last o line is the best cost
found (status timeout). A wall-clock guard of twice the limit plus 60 s sends SIGTERM, then SIGKILL. The measure is
the instructions retired (/usr/bin/time -l); conflicts, the encoder's counters and the times are recorded. Rows go to
results/c18_grid.csv; the run is resumable (a row in the CSV is not run again).
"""
import argparse
import csv
import hashlib
import json
import math
import os
import re
import signal
import statistics as st
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c13_grid as g  # noqa: E402
import maxcdcl_baseline as mb  # noqa: E402
from solver_input import original_input_flags  # noqa: E402

SOLVER = g.SOLVER_DIR
REPO = g.REPO_DIR
CSV = SOLVER / "results" / "c18_grid.csv"
CONFIGS = {"plain": [], "encode": ["-acdc-encode"], "check": ["-acdc-fixed"]}
ENC_KEYS = ["units", "one_clause", "counting", "void_count", "void_alo", "skip_fixed", "skip_gone", "form_plain",
            "form_seq", "form_gte", "clauses", "aux", "esc_aux", "term_aux"]
COLUMNS = ["group", "family", "instance", "config", "seed", "status", "exit_code", "best", "instructions", "real",
           "user", "conflicts", "decisions", "propagations", "rss", "vars", "hard", "soft"] + \
          [f"enc_{k}" for k in ENC_KEYS] + ["binary_sha", "commit"]
C17_FAMILIES = ["maxclique", "maxone", "kbtree", "drmx-cryptogen", "drmx-atmostk", "routing", "frb", "logic-synthesis",
                "max-realizability", "wqueens"]


def new_instances():
    out = []
    for f in C17_FAMILIES + ["ramsey"]:
        for p in sorted((REPO / "data" / "mse" / f / "maxsat_instances").rglob("*.wcnf")):
            out.append(("new", f, str(p.relative_to(REPO))))
    for r in csv.DictReader(open(REPO / "data" / "sets.csv")):
        if r["set"].startswith("mse-maxcut-"):
            out.append(("new", "maxcut", "data/" + r["instance"]))
    return out


def panel_instances():
    """The panel: the instances of the store before this grid (its own rows of the new group are left out; the
    first run of 15 Nov took them in by mistake, and the report ignores those rows)."""
    rows = [r for r in mb.load().values() if r["source"] != "c18_grid"]
    return [("panel", name, path) for name, path in sorted(mb.paths_of(rows).items())]


def header_counts(path):
    """Variables, hard and soft clauses of a WCNF file, in either format: the 2022 one ('h' lines are hard) or the
    older one (a top weight in the 'p wcnf' line; a clause of that weight or more is hard). C24 (18 Nov; the C20
    report): until then only 'h' lines counted as hard, and comment lines such as 'c{' counted as soft clauses."""
    nv = hard = soft = 0
    top = None
    with open(path) as f:
        for line in f:
            t = line.split()
            if not t or t[0].startswith("c"):
                continue
            if t[0] == "p":
                top = int(t[4]) if len(t) > 4 else None
                continue
            if t[0] == "h" or (top is not None and int(t[0]) >= top):
                hard += 1
            else:
                soft += 1
            nv = max([nv] + [abs(int(x)) for x in t[1:-1]])
    return nv, hard, soft


def run_one(binary, group, family, instance, config, seed, limit):
    flags = original_input_flags(binary) if config == "plain" else CONFIGS[config]
    cmd = ["/usr/bin/time", "-l", str(binary), *flags, f"-rnd-seed={seed}", f"-cpu-lim={limit}",
           str(REPO / instance)]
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
    row.update(group=group, family=family, instance=instance, config=config, seed=seed)
    return row


def do_run(a):
    binary = Path(a.binary)
    sha = hashlib.sha256(binary.read_bytes()).hexdigest()[:12]
    commit = subprocess.run(["git", "rev-parse", "--short", "HEAD"], capture_output=True, text=True,
                            cwd=SOLVER).stdout.strip()
    done = {(r["instance"], r["config"], r["seed"]) for r in g.read_rows(CSV)}
    store = mb.load()
    jobs = []
    for grp in a.group:
        if grp == "panel":
            for _, name, path in panel_instances():
                for s in range(1, 11):
                    for c in ("encode", "check"):
                        jobs.append(("panel", name, path, c, s, 1800))
        else:
            insts = new_instances()
            if a.limit:
                by = {}
                for x in insts:
                    by.setdefault(x[1], []).append(x)
                insts = [x for v in by.values() for x in v[:a.limit]]
            for _, fam, path in insts:
                for c in ("plain", "encode"):
                    if c == "plain" and (path, 1) in store:
                        continue  # MaxCDCL runs once per instance and seed; the store keeps its solved runs
                    jobs.append(("new", fam, path, c, 1, 60))
    jobs = [j for j in jobs if (j[2], j[3], str(j[4])) not in done]
    print(f"{len(jobs)} runs to make (binary {sha})", flush=True)
    new_file = not CSV.exists()
    fh = open(CSV, "a", newline="")
    w = csv.DictWriter(fh, fieldnames=COLUMNS, extrasaction="ignore")
    if new_file:
        w.writeheader()
    t0 = time.time()

    def task(j):
        grp, fam, path, c, s, lim = j
        name = path if grp == "new" else fam
        row = run_one(binary, grp, fam if grp == "new" else "panel", path, c, s, lim)
        row["instance"] = name
        row["vars"], row["hard"], row["soft"] = header_counts(REPO / path)
        row["binary_sha"], row["commit"] = sha, commit
        return j, row

    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for k, (j, row) in enumerate(ex.map(task, jobs), 1):
            w.writerow(row)
            fh.flush()
            if j[0] == "new" and j[3] == "plain" and row["status"] in ("ok", "unsat"):
                # into the store, once; a timeout depends on the limit and stays in this grid's CSV only
                srow = {f: row.get(f, "") for f in mb.FIELDS}
                srow.update(instance=j[2], path=j[2], optimum=row["best"], cycles="", source="c18_grid")
                mb.append([srow])
            if k % 25 == 0 or k == len(jobs):
                print(f"  {k}/{len(jobs)} runs, {time.time() - t0:.0f} s", flush=True)
    fh.close()
    return 0


def geo(xs):
    xs = [x for x in xs if x > 0]
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")


def do_report(a):
    rows = g.read_rows(CSV)
    store = mb.load()
    for r in rows:  # MaxCDCL's timeouts of the new group are in this grid's CSV only
        if r["group"] == "new" and r["config"] == "plain" and (r["instance"], 1) not in store:
            store[(r["instance"], 1)] = dict(r, optimum=r["best"])
    print("(a) The Max 2-SAT panel: instructions of our solver with -acdc-encode and of the check, as a ratio to "
          "MaxCDCL's (geometric mean over seeds 1 to 10; MaxCDCL from the store)\n")
    print("| instance | encode / MaxCDCL | check / MaxCDCL | encode solved | conflicts, encode / MaxCDCL |")
    print("|---|---:|---:|---:|---:|")
    allr = {"encode": [], "check": []}
    panel = {name for _, name, _ in panel_instances()}
    for name in sorted({r["instance"] for r in rows if r["group"] == "panel" and r["instance"] in panel}):
        cells = []
        conf = []
        solved = 0
        for c in ("encode", "check"):
            rs = []
            for r in rows:
                if r["group"] != "panel" or r["instance"] != name or r["config"] != c or r["status"] != "ok":
                    continue
                m = store.get((name, int(r["seed"])))
                if m and m["status"] == "ok":
                    rs.append(float(r["instructions"]) / float(m["instructions"]))
                    if c == "encode":
                        solved += 1
                        conf.append(float(r["conflicts"]) / max(1.0, float(m["conflicts"])))
            allr[c] += rs
            cells.append(f"{geo(rs):.2f}" if rs else "-")
        print(f"| {name} | {cells[0]} | {cells[1]} | {solved}/10 | {geo(conf):.2f} |")
    print(f"| all | {geo(allr['encode']):.2f} | {geo(allr['check']):.2f} | | |")
    news = [r for r in rows if r["group"] == "new"]
    fams = []
    for r in news:
        if r["family"] not in fams:
            fams.append(r["family"])
    print("\n(b) The new instances, 60 s of CPU: instances solved by MaxCDCL and by our solver with -acdc-encode\n")
    print("| family | instances | MaxCDCL solved | ours solved | both | only MaxCDCL | only ours |")
    print("|---|---:|---:|---:|---:|---:|---:|")
    tot = [0] * 6
    ratios = {}
    for f in fams:
        enc = {r["instance"]: r for r in news if r["family"] == f and r["config"] == "encode"}
        mc = {i: store.get((i, 1)) for i in enc}
        n = len(enc)
        ms = {i for i, m in mc.items() if m and m["status"] == "ok"}
        es = {i for i, r in enc.items() if r["status"] == "ok"}
        cells = [n, len(ms), len(es), len(ms & es), len(ms - es), len(es - ms)]
        tot = [x + y for x, y in zip(tot, cells)]
        ratios[f] = [float(enc[i]["instructions"]) / float(mc[i]["instructions"]) for i in ms & es
                     if enc[i]["instructions"] and mc[i]["instructions"]]
        print(f"| {f} | " + " | ".join(str(x) for x in cells) + " |")
    print("| all | " + " | ".join(str(x) for x in tot) + " |")
    print("\n(c) The new instances solved by both: instructions of our solver with -acdc-encode as a ratio to MaxCDCL's "
          "(geometric mean)\n")
    print("| family | instances | encode / MaxCDCL |")
    print("|---|---:|---:|")
    allv = []
    for f in fams:
        allv += ratios[f]
        print(f"| {f} | {len(ratios[f])} | {geo(ratios[f]):.2f} |" if ratios[f] else f"| {f} | 0 | - |")
    print(f"| all | {len(allv)} | {geo(allv):.2f} |")
    print("\n(c2) Where the time goes, on the instances solved by both: those MaxCDCL needs at least 1 s of CPU for, "
          "as ratios of ours to MaxCDCL's (geometric means), and the median CPU time of the others\n")
    print("| family | at least 1 s | instructions | conflicts | instructions per conflict | under 1 s | "
          "CPU s, MaxCDCL | CPU s, ours |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|")
    for f in fams:
        big, small = [], []
        for r in news:
            if r["family"] != f or r["config"] != "encode" or r["status"] != "ok":
                continue
            m = store.get((r["instance"], 1))
            if not m or m["status"] != "ok":
                continue
            (big if float(m["user"] or 0) >= 1.0 else small).append((m, r))
        ir = [float(e["instructions"]) / float(m["instructions"]) for m, e in big]
        cr = [max(1.0, float(e["conflicts"])) / max(1.0, float(m["conflicts"])) for m, e in big]
        pc = [x / y for x, y in zip(ir, cr)]
        ms = st.median(float(m["user"]) for m, _ in small) if small else float("nan")
        es = st.median(float(e["user"]) for _, e in small) if small else float("nan")
        cells = [f"{geo(v):.2f}" if v else "-" for v in (ir, cr, pc)]
        print(f"| {f} | {len(big)} | " + " | ".join(cells) + f" | {len(small)} | {ms:.2f} | {es:.2f} |")
    print("\n(d) Coverage and size of the encoding on the new instances (sums over the family's instances)\n")
    print("| family | variables | with a clause | units | one clause | counting | void | clauses / formula | "
          "auxiliary / variables |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|---:|")
    for f in fams:
        rr = [r for r in news if r["family"] == f and r["config"] == "encode" and r["enc_clauses"] != ""]
        if not rr:
            continue

        def tot_(k):
            return sum(float(r[k] or 0) for r in rr)

        nv = tot_("vars")
        cover = tot_("enc_units") + tot_("enc_one_clause") + tot_("enc_counting")
        print(f"| {f} | {int(nv)} | {cover / nv:.0%} | {int(tot_('enc_units'))} | {int(tot_('enc_one_clause'))} | "
              f"{int(tot_('enc_counting'))} | {int(tot_('enc_void_count') + tot_('enc_void_alo'))} | "
              f"{tot_('enc_clauses') / max(1, tot_('hard') + tot_('soft')):.2f} | {tot_('enc_aux') / nv:.2f} |")
    print("\n(e) Unsolved by both: best cost of our solver against MaxCDCL's (instances where ours is lower, equal, "
          "higher)\n")
    print("| family | unsolved by both | ours lower | equal | ours higher |")
    print("|---|---:|---:|---:|---:|")
    for f in fams:
        enc = {r["instance"]: r for r in news if r["family"] == f and r["config"] == "encode"}
        cmp_ = [0, 0, 0]
        k = 0
        for i, r in enc.items():
            m = store.get((i, 1))
            if not m or m["status"] == "ok" or r["status"] == "ok" or r["best"] == "" or m["optimum"] == "":
                continue
            k += 1
            d = int(r["best"]) - int(m["optimum"])
            cmp_[0 if d < 0 else 1 if d == 0 else 2] += 1
        if k:
            print(f"| {f} | {k} | {cmp_[0]} | {cmp_[1]} | {cmp_[2]} |")
    bad = [r for r in rows if r["status"] not in ("ok", "timeout", "unsat")]
    wrong = []
    for r in news:
        m = store.get((r["instance"], 1))
        if r["config"] == "encode" and r["status"] == "ok" and m and m["status"] == "ok" and r["best"] != m["optimum"]:
            wrong.append(r["instance"])
    print(f"\nruns with another status: {len(bad)} {sorted({r['status'] for r in bad})}; "
          f"optima that differ from MaxCDCL's: {len(wrong)} {wrong[:5]}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("run")
    p.add_argument("--group", nargs="*", default=["panel", "new"], choices=["panel", "new"])
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--limit", type=int, default=0, help="instances per family of the new group (0: all)")
    p.add_argument("--binary", default=str(g.DEFAULT_BINARY))
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
