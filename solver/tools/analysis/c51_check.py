#!/usr/bin/env python3
"""C51 (23 Nov): the escape tests' rule and bound, checked on the 560 files of C35's encoder check.

    python3 -I tools/analysis/c51_check.py run [--jobs 6] [--label c51_rule_check]
    python3 -I tools/analysis/c51_check.py report [--label c51_rule_check]

The user, 23 Nov: "Why not try to fix something and then run a long test again?" C51 bounds the work of the encoder's
escape tests in propagation ticks (both encoders, core/AcdcEncode.cc; default 10^8 ticks). Where the bound is not
reached, the encoder must write what it wrote before: the debug builds with the default switches and
-acdc-encode-dump run every file of C35's encoder check once (seed 1; 3 s, then 30 and 120 s while the encoder has not
finished, as c47_check.py), and their encoder lines (the dump and the summary without the search's counters and the
new keys esc_ticks, esc_ticks_max, esc_skipped) must equal those of C47's check in its default mode
(results/raw/c47_check/old/), made by the binaries before C51. A file where the bound was reached (esc_skipped > 0)
is reported apart. Rows go to results/<label>.csv, outputs to results/raw/<label>/<family>/.

Label c51_check (23 Nov, 22:17): the first version, the bound alone (10^8 ticks). Label c51_rule_check: the version
the user chose ("Yes, replace it with that rule"): a longer escape is tested only when its result can change what
is written, the bound (10^9) a safety net. The skipped tests leave out their "dead" lines of the dump and change the
counters of the tests, so the comparison leaves out those lines and the keys esc_tests, esc_dead and esc_gated; the
units, the constraints and every clause written must be the same.

Label c51_yield_check (24 Nov): the random order with the yield stop. Label c51_switch_identity (24 Nov; the user: "Yes,
implement both"): a phase switches from its random trial to the list's order, and the escapes refuted in a round are
kept for the later rounds; their counters esc_switches and esc_carried are left out as well.
"""
import argparse
import csv
import json
import shutil
import sys
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c35_enccheck as E  # noqa: E402
import c46_check as C46  # noqa: E402

RES = D.RES
LABEL = "c51_rule_check"
RAW = RES / "raw" / LABEL
OLD = RES / "raw" / "c47_check" / "old"
OUT = RES / f"{LABEL}.csv"


def set_label(label):
    global LABEL, RAW, OUT
    LABEL, RAW, OUT = label, RES / "raw" / label, RES / f"{label}.csv"
SEED, LIMITS = 1, [3, 30, 120]
NEW_KEYS = ("esc_ticks", "esc_ticks_max", "esc_skipped", "esc_gated", "esc_tests", "esc_dead",
            "esc_stopped", "esc_stops", "esc_yield", "esc_seed",  # these four: the yield version (24 Nov)
            "esc_switches", "esc_carried")  # the switch and the records (24 Nov, c51_switch_identity)
FIELDS = ["family", "file", "solver", "limit", "complete", "esc_tests", "esc_ticks", "esc_skipped", "esc_gated",
          "dead_before", "dead_now", "enc_time", "result", "detail"]


def lines(text):
    out, summary = [], None
    for ln in text.splitlines():
        if ln.startswith("c acdc-encode {"):
            j = json.loads(ln[len("c acdc-encode "):])
            for k in C46.SEARCH_KEYS + NEW_KEYS:
                j.pop(k, None)
            summary = "c acdc-encode " + json.dumps(j, sort_keys=True)
        elif ln.startswith("c acdc-enc ") and not ln.startswith(("c acdc-enc dead ", "c acdc-enc nsdead ")):
            out.append(ln)
    return None if summary is None else out + [summary]


def run_file(job):
    fam, f, solver, binary = job
    outdir = RAW / fam
    outdir.mkdir(parents=True, exist_ok=True)
    name = Path(f).name
    path = outdir / f"{name}.txt"
    row = dict(family=fam, file=name, solver=solver)
    for limit in LIMITS:
        run_dir = outdir / f".run_{name}"
        run_dir.mkdir(exist_ok=True)
        D.run_one(binary, f, E.DEFAULT + ["-acdc-encode-dump"], SEED, limit, run_dir)
        (run_dir / D.raw_name(f, SEED)).replace(path)
        run_dir.rmdir()
        text = path.read_text(errors="replace")
        js = None
        for ln in reversed(text.splitlines()):
            if ln.startswith("c acdc-encode {"):
                js = json.loads(ln[len("c acdc-encode "):])
                break
        written = sum(1 for ln in text.splitlines() if ln.startswith("c acdc-enc clause "))
        complete = js is not None and js.get("rounds", 0) >= 1 and written == js.get("clauses", -1)
        row.update(limit=limit, complete=int(complete))
        if complete:
            row.update(esc_tests=js.get("esc_tests"), esc_ticks=js.get("esc_ticks"), esc_skipped=js.get("esc_skipped"),
                       esc_gated=js.get("esc_gated"), enc_time=js.get("time"))
            break
    old = OLD / fam / f"{name}.txt"
    dead = lambda s: sum(1 for ln in s.splitlines() if ln.startswith(("c acdc-enc dead ", "c acdc-enc nsdead ")))  # noqa: E731
    row.update(dead_before=dead(old.read_text(errors="replace")) if old.exists() else "",
               dead_now=dead(path.read_text(errors="replace")))
    a = lines(old.read_text(errors="replace")) if old.exists() else None
    b = lines(path.read_text(errors="replace"))
    if a is None or b is None:
        row.update(result="incomplete", detail="no summary in one of the two")
    elif a == b:
        row.update(result="same", detail="")
    else:
        i = next((i for i, (p, q) in enumerate(zip(a, b)) if p != q), min(len(a), len(b)))
        row.update(result="different", detail=f"line {i}: {(a[i] if i < len(a) else '-')[:120]} / "
                                               f"{(b[i] if i < len(b) else '-')[:120]}")
    return row


def do_run(a):
    bins = {}
    RAW.mkdir(parents=True, exist_ok=True)
    for solver in ("maxacdc", "wmaxacdc"):
        src = C46.SIMP[solver] / solver
        dst = RAW / f"{solver}_debug_{D.sha(src)}"
        if not dst.exists():
            shutil.copy2(src, dst)
        bins[solver] = dst
    D.check_label(RAW, dict(binaries={s: b.name for s, b in bins.items()}, seed=SEED, flags=E.DEFAULT, limits=LIMITS))
    jobs = [(fam, f, E.FAMILIES[fam][1], bins[E.FAMILIES[fam][1]]) for fam in E.FAMILIES for f in E.files(fam)]
    rows = []
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for n, fut in enumerate(as_completed([ex.submit(run_file, j) for j in jobs]), 1):
            r = fut.result()
            rows.append(r)
            if r["result"] != "same" or (r.get("esc_skipped") or 0) > 0:
                print("  ", r["family"], r["file"], r["result"], "skipped", r.get("esc_skipped"), r["detail"][:200],
                      flush=True)
            if n % 100 == 0:
                print(f"  {n}/{len(jobs)} runs", flush=True)
    rows.sort(key=lambda r: (r["family"], r["file"]))
    with open(OUT, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=FIELDS, extrasaction="ignore")
        w.writeheader()
        w.writerows(rows)
    return do_report(a)


def compare_one(fam, name):
    path = RAW / fam / f"{name}.txt"
    old = OLD / fam / f"{name}.txt"
    a = lines(old.read_text(errors="replace")) if old.exists() else None
    b = lines(path.read_text(errors="replace")) if path.exists() else None
    if a is None or b is None:
        return "incomplete", "no summary in one of the two"
    if a == b:
        return "same", ""
    i = next((i for i, (p, q) in enumerate(zip(a, b)) if p != q), min(len(a), len(b)))
    return "different", f"line {i}: {(a[i] if i < len(a) else '-')[:120]} / {(b[i] if i < len(b) else '-')[:120]}"


def do_compare(a):
    """The comparison again from the saved outputs (24 Nov: the yield version's new summary keys were first not left
    out, so every file showed a difference in its summary line)."""
    rows = list(csv.DictReader(open(OUT)))
    for r in rows:
        r["result"], r["detail"] = compare_one(r["family"], r["file"])
    with open(OUT, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=FIELDS, extrasaction="ignore")
        w.writeheader()
        w.writerows(rows)
    return do_report(a)


def do_report(a):
    rows = list(csv.DictReader(open(OUT)))
    print("| family | files | same as before | different | incomplete | bound reached | with tests left out by the "
          "rule | largest esc_ticks |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|")
    for fam in E.FAMILIES:
        rs = [r for r in rows if r["family"] == fam]
        if not rs:
            continue
        ticks = [int(r["esc_ticks"] or 0) for r in rs]
        print(f"| {fam} | {len(rs)} | {sum(r['result'] == 'same' for r in rs)} | "
              f"{sum(r['result'] == 'different' for r in rs)} | {sum(r['result'] == 'incomplete' for r in rs)} | "
              f"{sum(int(r['esc_skipped'] or 0) > 0 for r in rs)} | {sum(int(r.get('esc_gated') or 0) > 0 for r in rs)} | "
              f"{max(ticks):,} |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("--jobs", type=int, default=6)
    r.add_argument("--label", default="c51_rule_check")
    cp = sub.add_parser("compare")
    cp.add_argument("--label", default="c51_rule_check")
    rp = sub.add_parser("report")
    rp.add_argument("--label", default="c51_rule_check")
    a = ap.parse_args(argv[1:])
    if getattr(a, "label", None):
        set_label(a.label)
    return {"run": do_run, "compare": do_compare, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
