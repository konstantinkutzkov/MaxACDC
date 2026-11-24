#!/usr/bin/env python3
"""C51 (24 Nov): the final builds end to end: the known optimum and a valid model on solved instances of every family.

    python3 -I tools/analysis/c51_e2e.py run [--jobs 6]
    python3 -I tools/analysis/c51_e2e.py report

The user, 24 Nov: "Yes, start with the three items" (before the experiments: the crash on shifted-sphere, this run, the
real-file checks in the gate). The encoder checks' 365 solved runs all reached the optimum known from the MaxSAT
Evaluations with valid models, but with builds before the switch, the records, the inlined chains and the faster form
choice; those changes write the same encodings on the files checked, and this run checks the final release builds
themselves. The sample: the instances the yield version's long test solved (results/c51_yield_enccheck.csv, status ok)
whose optimum is known (results/c49_lists.csv), one per family and kind, the one that took longest (the most search).
Each runs once with its solver's release build (MaxACDC unweighted, WMaxACDC weighted), the default switches and seed 1,
with a limit of three times the earlier time, at least 30 s and at most 300 s. A run passes when it ends with the
optimum (exit 30), the cost of its last o line equals the known optimum and its model satisfies the hard clauses
(c19_dev.check_model). Rows go to results/c51_e2e.csv, outputs to results/raw/c51_e2e/.
"""
import argparse
import csv
import shutil
import subprocess
import sys
import time
from collections import Counter
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c35_enccheck as E  # noqa: E402
import c49_enccheck as B  # noqa: E402

RES = D.RES
RAW = RES / "raw" / "c51_e2e"
OUT = RES / "c51_e2e.csv"
TMP = B.TMP.parent / "c51_e2e_tmp"
SRC = {"unweighted": D.SOLVER / "maxacdc" / "code" / "simp" / "maxacdc_release",
       "weighted": D.SOLVER / "wmaxacdc" / "code" / "simp" / "wmaxacdc_release"}
FIELDS = ["family", "kind", "hash", "solver", "binary_sha", "limit", "before_user", "status", "exit_code", "user",
          "best", "optimum", "result", "model_error"]


def sample():
    lists = {r["hash"]: r for r in csv.DictReader(open(RES / "c49_lists.csv"))}
    best = {}
    for r in csv.DictReader(open(RES / "c51_yield_enccheck.csv")):
        opt = lists.get(r["hash"], {}).get("optimal_cost", "unknown")
        if r["status"] != "ok" or opt in ("", "unknown"):
            continue
        k = (r["family"], r["kind"])
        if k not in best or float(r["user"]) > float(best[k]["user"]):
            best[k] = dict(r, optimum=int(float(opt)))
    return sorted(best.values(), key=lambda r: (r["kind"], r["family"]))


def task(bins, r):
    kind, h = r["kind"], r["hash"]
    row = {k: r[k] for k in ("family", "kind", "hash")}
    row.update(solver=bins[kind].name, binary_sha=D.sha(bins[kind]), before_user=r["user"], optimum=r["optimum"])
    limit = int(min(300, max(30, 3 * float(r["user"]))))
    row["limit"] = limit
    tmp = TMP / f"{kind}_{h}.wcnf"
    run_dir = RAW / "run" / f"{kind}_{h}"
    run_dir.mkdir(parents=True, exist_ok=True)
    try:
        if r["file"].endswith(".xz"):
            with open(tmp, "wb") as fh:
                subprocess.run(["xz", "-dc", str(D.REPO / r["file"])], stdout=fh, check=True)
            path = str(tmp)
        else:  # 24 Nov: the files on disk before C49 are not compressed
            path = str(D.REPO / r["file"])
        out = D.run_one(bins[kind], path, E.DEFAULT, 1, limit, run_dir)
        row.update({k: out.get(k, "") for k in ("status", "exit_code", "user", "best", "model_error")})
        ok = out.get("status") == "ok" and out.get("best") != "" and int(out["best"]) == r["optimum"]
        row["result"] = "pass" if ok else ("wrong optimum" if out.get("status") == "ok" else out.get("status", "?"))
    except Exception as e:  # recorded, so that one failing run does not stop the batch
        row.update(result=f"error {type(e).__name__}: {e}"[:200])
    finally:
        if tmp.exists():
            tmp.unlink()
    return row


def do_run(a):
    RAW.mkdir(parents=True, exist_ok=True)
    TMP.mkdir(parents=True, exist_ok=True)
    bins = {}
    for kind, src in SRC.items():  # frozen copies, so that a later build cannot change a running batch
        dst = RAW / f"{src.name}_{D.sha(src)}"
        if not dst.exists():
            shutil.copy2(src, dst)
        bins[kind] = dst
    jobs = sample()
    n_all = len(jobs)
    if a.retry and OUT.exists():  # 24 Nov: only the instances that did not pass, the others kept
        keep = [r for r in csv.DictReader(open(OUT)) if r["result"] == "pass"]
        done = {(r["kind"], r["hash"]) for r in keep}
        jobs = [j for j in jobs if (j["kind"], j["hash"]) not in done]
    else:
        keep = []
    D.check_label(RAW, dict(binaries={k: b.name for k, b in bins.items()}, flags=E.DEFAULT, n=n_all))
    P.wait_for_load(a.max_load)
    print(f"{len(jobs)} instances ({Counter(j['kind'] for j in jobs)}), {time.strftime('%H:%M:%S')}", flush=True)
    rows = list(keep)
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for fut in as_completed([ex.submit(task, bins, j) for j in jobs]):
            row = fut.result()
            rows.append(row)
            if row["result"] != "pass":
                print(f"  {row['family'][:32]:32s} {row['kind'][:3]} {row['result']} best {row.get('best')} "
                      f"optimum {row['optimum']} {row.get('model_error', '')}", flush=True)
    rows.sort(key=lambda r: (r["kind"], r["family"]))
    with open(OUT, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=FIELDS, extrasaction="ignore")
        w.writeheader()
        w.writerows(rows)
    return do_report(a)


def do_report(a):
    rows = list(csv.DictReader(open(OUT)))
    c = Counter(r["result"] for r in rows)
    print(f"{len(rows)} instances: {dict(c)}")
    for r in rows:
        if r["result"] != "pass":
            print(f"  {r['family']} {r['kind']} {r['hash'][:8]}: {r['result']}, best {r['best']}, optimum {r['optimum']}, "
                  f"limit {r['limit']} s (before {r['before_user']} s)")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("--jobs", type=int, default=6)
    r.add_argument("--max-load", type=float, default=4.0)
    r.add_argument("--retry", action="store_true")  # only the instances that did not pass
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
