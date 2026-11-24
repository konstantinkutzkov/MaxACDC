#!/usr/bin/env python3
"""C47, step 2 (23 Nov): the new budget and the identical clauses written once, checked on the 560 files of C35's
encoder check against the Python copy of the encoders (tools/analysis/c47_measure.py). No timed runs.

    python3 -I tools/analysis/c47_check.py run [--jobs 4]
    python3 -I tools/analysis/c47_check.py compare [--jobs 3]
    python3 -I tools/analysis/c47_check.py report

The user, 23 Nov: "Yes, start C47 step 2 with the code and checks" (PLAN.md, C47, step 2). The debug builds of both
solvers with the code of step 2 (frozen by checksum in results/raw/c47_check/) run every file of C35's encoder check
once per mode, seed 1, with the default switches of that check and -acdc-encode-dump:
  old    the default: C20's estimate, every clause written;
  dedup  -acdc-dedup: each identical clause written once;
  new    -acdc-budget-measure=1 -acdc-dedup: the budget counts the clauses and literals a constraint adds after the
         inlining, each within 2 times the formula's, and each identical clause is written once.
A run whose encoder did not finish within 3 s of CPU (no summary line, or fewer clause lines than it counts) is
repeated with 30 and then 120 s. compare checks (1) that old gives the dump of C46's identity check
(results/raw/c46_check/identity/, made by the binaries before step 2): the same lines, the summary without the
search's counters and the new keys; (2) that every mode gives what the Python copy computes from the dump's
formula (c47_measure.check_file): the constraints, the encoder's counters (the new ones too) and every clause
written, in order. Rows go to results/c47_check.csv, outputs to results/raw/c47_check/<mode>/<family>/.
"""
import argparse
import csv
import json
import shutil
import sys
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor, as_completed
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c35_enccheck as E  # noqa: E402
import c46_check as C46  # noqa: E402

RES = D.RES
LABEL = "c47_check"
RAW = RES / "raw" / LABEL
OUT = RES / f"{LABEL}.csv"
SEED = 1
LIMITS = [3, 30, 120]
MODES = {
    "old": [],
    "dedup": ["-acdc-dedup"],
    "new": ["-acdc-budget-measure=1", "-acdc-dedup"],
}
NEW_KEYS = ["measure", "dedup", "budget_used_lits", "ns_used_lits", "dup_skipped", "sized_alone", "sized_formula",
            "too_big"]
FIELDS = ["family", "file", "solver", "mode", "limit", "complete", "clauses", "literals", "budget_kept", "ns_kept",
          "dup_skipped", "sized_alone", "sized_formula", "too_big", "enc_time", "vs_c46", "vs_copy", "detail"]


def binaries():
    """The debug builds, copied to RAW and named by their checksums (the manifest keeps them)."""
    out = {}
    RAW.mkdir(parents=True, exist_ok=True)
    for solver in ("maxacdc", "wmaxacdc"):
        src = C46.SIMP[solver] / solver
        dst = RAW / f"{solver}_debug_{D.sha(src)}"
        if not dst.exists():
            shutil.copy2(src, dst)
        out[solver] = dst
    return out


def summary(text):
    for ln in reversed(text.splitlines()):
        if ln.startswith("c acdc-encode {"):
            return json.loads(ln[len("c acdc-encode "):])
    return None


def run_file(job):
    fam, f, solver, mode, binary = job
    outdir = RAW / mode / fam
    outdir.mkdir(parents=True, exist_ok=True)
    path = outdir / f"{Path(f).name}.txt"
    row = dict(family=fam, file=Path(f).name, solver=solver, mode=mode)
    for limit in LIMITS:
        run_dir = outdir / f".run_{Path(f).name}"  # one file at a time per folder: run_one names its output by f
        run_dir.mkdir(exist_ok=True)
        D.run_one(binary, f, E.DEFAULT + MODES[mode] + ["-acdc-encode-dump"], SEED, limit, run_dir)
        (run_dir / D.raw_name(f, SEED)).replace(path)
        run_dir.rmdir()
        text = path.read_text(errors="replace")
        js = summary(text)
        written = sum(1 for ln in text.splitlines() if ln.startswith("c acdc-enc clause "))
        complete = js is not None and js.get("rounds", 0) >= 1 and written == js.get("clauses", -1)
        row.update(limit=limit, complete=int(complete))
        if complete:
            row.update({k: js.get(k, "") for k in ("clauses", "literals", "budget_kept", "ns_kept", "dup_skipped",
                                                   "sized_alone", "sized_formula", "too_big")}, enc_time=js.get("time"))
            break
    return row


def do_run(a):
    bins = binaries()
    D.check_label(RAW, dict(binaries={s: b.name for s, b in bins.items()}, seed=SEED, flags=E.DEFAULT, modes=MODES,
                            limits=LIMITS, families={k: list(v) for k, v in E.FAMILIES.items()}))
    jobs = [(fam, f, E.FAMILIES[fam][1], mode, bins[E.FAMILIES[fam][1]])
            for fam in E.FAMILIES for f in E.files(fam) for mode in MODES]
    rows, n = [], 0
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for fut in as_completed([ex.submit(run_file, j) for j in jobs]):
            rows.append(fut.result())
            n += 1
            if n % 100 == 0:
                print(f"  {n}/{len(jobs)} runs", flush=True)
    write_rows(rows)
    bad = [r for r in rows if not r["complete"]]
    print(f"{len(rows)} runs, {len(bad)} incomplete -> {OUT}")
    return 0


def write_rows(rows):
    rows.sort(key=lambda r: (r["family"], r["file"], list(MODES).index(r["mode"])))
    with open(OUT, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=FIELDS, extrasaction="ignore")
        w.writeheader()
        w.writerows(rows)


def compare_one(key):
    """(key, vs_c46, vs_copy, detail) for one output."""
    sys.path.insert(0, str(HERE))
    import c47_measure as M
    fam, name, mode = key
    path = RAW / mode / fam / f"{name}.txt"
    vs_c46 = ""
    if mode == "old":
        ref = C46.RAW / "identity" / fam / f"{name}.c46.txt"
        a = C46.enc_lines(ref.read_text(errors="replace"))
        lines = path.read_text(errors="replace").splitlines()
        b, out = None, []
        for ln in lines:
            if ln.startswith("c acdc-encode {"):
                j = json.loads(ln[len("c acdc-encode "):])
                for k in C46.SEARCH_KEYS + tuple(NEW_KEYS):
                    j.pop(k, None)
                b = "c acdc-encode " + json.dumps(j, sort_keys=True)
            elif ln.startswith("c acdc-enc "):
                out.append(ln)
        vs_c46 = "same" if b is not None and a == out + [b] else "different"
    r = M.check_file(path)
    return key, vs_c46, r["status"], "; ".join(r.get("detail") or [])[:300]


def do_compare(a):
    rows = list(csv.DictReader(open(OUT)))
    keys = [(r["family"], r["file"], r["mode"]) for r in rows if r["complete"] == "1"]
    res = {}
    with ProcessPoolExecutor(max_workers=a.jobs) as ex:
        futs = [ex.submit(compare_one, k) for k in sorted(keys, key=lambda k: (k[0] != "set-covering", k))]
        for n, fut in enumerate(as_completed(futs), 1):
            k, v46, vcopy, detail = fut.result()
            res[k] = (v46, vcopy, detail)
            if vcopy != "same" or v46 == "different":
                print("  ", k, v46, vcopy, detail, flush=True)
            if n % 200 == 0:
                print(f"  {n}/{len(futs)} compared", flush=True)
    for r in rows:
        v = res.get((r["family"], r["file"], r["mode"]))
        if v:
            r["vs_c46"], r["vs_copy"], r["detail"] = v
    write_rows(rows)
    return do_report(a)


def do_report(a):
    rows = list(csv.DictReader(open(OUT)))
    print("| family | mode | files | complete | same as C46's dump | same as the copy | clauses | literals | "
          "duplicates skipped | constraints kept |")
    print("|---|---|---:|---:|---:|---:|---:|---:|---:|---:|")
    for fam in E.FAMILIES:
        for mode in MODES:
            rs = [r for r in rows if r["family"] == fam and r["mode"] == mode]
            if not rs:
                continue
            ok = [r for r in rs if r["complete"] == "1"]

            def tot(k):
                return sum(int(r[k] or 0) for r in ok)

            print(f"| {fam} | {mode} | {len(rs)} | {len(ok)} | "
                  f"{sum(r['vs_c46'] == 'same' for r in rs) if mode == 'old' else ''} | "
                  f"{sum(r['vs_copy'] == 'same' for r in rs)} | {tot('clauses'):,} | {tot('literals'):,} | "
                  f"{tot('dup_skipped'):,} | {tot('budget_kept') + tot('ns_kept'):,} |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("--jobs", type=int, default=4)
    c = sub.add_parser("compare")
    c.add_argument("--jobs", type=int, default=3)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "compare": do_compare, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
