#!/usr/bin/env python3
"""C20: rules of selection on a sample of the pilot with hard clauses (solver/PLAN.md, C20). Run in solver/:

    python3 tools/analysis/c20_sample.py select
    python3 tools/analysis/c20_sample.py run --label NAME --binary PATH --flags=... [--jobs 6] [--max-load 4]
    python3 tools/analysis/c20_sample.py compare --labels NAME [NAME ...]

The sample (results/c20_sample.csv): the pilot's new instances (tools/analysis/c18_grid.py) that have hard clauses,
on which step 7c writes constraints, and that MaxCDCL solves in 1 to 60 s (the store, seed 1). A run uses seed 1 and
60 s of CPU, as the pilot did, with -acdc-encode and the given switches; every row goes to
results/c20_sample_<label>.csv, the complete stdout to results/raw/c20_sample_<label>/ (not committed) with a frozen
copy of the binary. compare reads MaxCDCL from the store and step 7c from results/c18_step7c.csv (label 7c).
"""
import argparse
import csv
import math
import shlex
import shutil
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402

RES = D.RES
SAMPLE = RES / "c20_sample.csv"
LIMIT, SEED = 60, 1


def hard_clauses(path):
    """(hard clauses, of them with at most 3 literals) of a WCNF file, old or new format."""
    top, nh, short = None, 0, 0
    with open(D.REPO / path) as fh:
        for line in fh:
            t = line.split()
            if not t or t[0] == "c":
                continue
            if t[0] == "p":
                top = int(t[4]) if len(t) > 4 else None
                continue
            if t[0] == "h" or (top is not None and int(t[0]) >= top):
                nh += 1
                short += (len(t) - 2) <= 3
    return nh, short


def do_select(a):
    store = D.stored_by_path()
    rows = []
    for r in csv.DictReader(open(RES / "c18_step7c.csv")):
        if r["group"] != "new" or r["seed"] != str(SEED):
            continue
        m = store.get((r["instance"], SEED))
        cons = int(r["enc_counting"] or 0) + int(r["enc_one_clause"] or 0)
        if m is None or cons == 0 or not (1 <= float(m["user"]) <= LIMIT):
            continue
        nh, short = hard_clauses(r["instance"])
        if nh:
            rows.append(dict(family=r["family"], instance=r["instance"], hard=nh, short_hard=short,
                             maxcdcl_user=m["user"]))
    rows.sort(key=lambda r: (r["family"], r["instance"]))
    with open(SAMPLE, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=list(rows[0]))
        w.writeheader()
        w.writerows(rows)
    print(f"{len(rows)} instances in {SAMPLE.relative_to(D.SOLVER)}")
    return 0


def do_run(a):
    out_csv = RES / f"c20_sample_{a.label}.csv"
    raw = RES / "raw" / f"c20_sample_{a.label}"
    (raw / "out").mkdir(parents=True, exist_ok=True)
    frozen = raw / "maxacdc"
    bsha = D.sha(a.binary)
    if frozen.exists() and D.sha(frozen) != bsha:
        sys.exit(f"{frozen} holds another binary; a label belongs to one binary")
    if not frozen.exists():
        shutil.copy2(a.binary, frozen)
    extra = shlex.split(a.flags) if a.flags else []
    cm = D.commit()
    D.check_label(raw, dict(binary=bsha, flags=extra, seed=SEED, limit=LIMIT,
                            instances=D.list_sha(r["instance"] for r in D.read(SAMPLE))),
                  D.read(out_csv), " ".join(["encode"] + extra))
    done = {r["instance"] for r in D.read(out_csv)}
    jobs = [r for r in D.read(SAMPLE) if r["instance"] not in done]
    print(f"{len(jobs)} runs of label {a.label} ({bsha}, {' '.join(extra)}), {LIMIT} s", flush=True)
    P.wait_for_load(a.max_load)
    t0 = time.time()

    def task(r):
        row = D.run_one(frozen, r["instance"], ["-acdc-encode"] + extra, SEED, LIMIT, raw / "out")
        row.update(group="c20_sample", family=r["family"], instance=r["instance"], config=" ".join(["encode"] + extra),
                   seed=SEED, limit=LIMIT, binary_sha=bsha, commit=cm)
        return row

    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for k, row in enumerate(ex.map(task, jobs), 1):
            D.append(out_csv, [row], D.FIELDS)
            if k % 30 == 0 or k == len(jobs):
                print(f"  {k}/{len(jobs)} runs, {time.time() - t0:.0f} s", flush=True)
    return 0


def do_compare(a):
    S = D.read(SAMPLE)
    store = D.stored_by_path()
    m = {r["instance"]: dict(store[(r["instance"], SEED)], best=store[(r["instance"], SEED)]["optimum"]) for r in S}
    runs = {}
    for lab in a.labels:
        if lab == "7c":
            runs[lab] = {r["instance"]: r for r in csv.DictReader(open(RES / "c18_step7c.csv"))
                         if r["group"] == "new" and r["seed"] == str(SEED)}
        else:
            runs[lab] = {r["instance"]: r for r in D.read(RES / f"c20_sample_{lab}.csv")}
    ok = lambda r: r is not None and r["status"] == "ok"  # noqa: E731
    geo = lambda xs: math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")  # noqa: E731
    fam = {}
    for r in S:
        fam.setdefault(r["family"], []).append(r["instance"])
    print(f"The sample: {len(S)} instances with hard clauses, seed {SEED}, {LIMIT} s. Each cell: instructions against "
          "MaxCDCL (geometric mean where both solve), then runs solved; MaxCDCL solves every instance.\n")
    print("| family | instances | " + " | ".join(a.labels) + " |")
    print("|---|---:|" + "---:|" * len(a.labels))
    allr = {lab: [] for lab in a.labels}
    for f, ks in sorted(fam.items(), key=lambda x: -len(x[1])):
        cells = []
        for lab in a.labels:
            ins = [float(runs[lab][k]["instructions"]) / float(m[k]["instructions"]) for k in ks
                   if ok(runs[lab].get(k))]
            allr[lab] += ins
            cells.append(f"{geo(ins):.2f} ({sum(ok(runs[lab].get(k)) for k in ks)})" if ins else "- (0)")
        print(f"| {f} | {len(ks)} | " + " | ".join(cells) + " |")
    print(f"| all | {len(S)} | " + " | ".join(f"{geo(allr[lab]):.2f} ({len(allr[lab])})" for lab in a.labels) + " |")
    for lab in a.labels:
        wrong = [k for k, r in runs[lab].items() if k in m and ok(r) and str(r.get("best", "")) not in ("", str(m[k]["best"]))]
        bad = [r["status"] for k, r in runs[lab].items() if k in m and r["status"] not in ("ok", "timeout")]
        print(f"{lab}: optima that differ from MaxCDCL's {len(wrong)}; runs with another status {len(bad)}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("select")
    p = sub.add_parser("run")
    p.add_argument("--label", required=True)
    p.add_argument("--binary", required=True)
    p.add_argument("--flags", default="")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    p = sub.add_parser("compare")
    p.add_argument("--labels", nargs="+", required=True)
    a = ap.parse_args(argv[1:])
    return {"select": do_select, "run": do_run, "compare": do_compare}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
