#!/usr/bin/env python3
"""C51 (24 Nov): the faster choice of the counting forms, checked on counting-heavy files against the previous builds.

    python3 -I tools/analysis/c51_form_check.py run [--jobs 4]
    python3 -I tools/analysis/c51_form_check.py report

The user, 24 Nov: "Yes, implement it" (notes/c51_form_choice.md). The totalizer's counts are computed without walking
the pairs of values and the plain family of unit weights as a binomial; every chosen form and every clause written must
stay the same. The sample: one small file each of the kinds where the forms are chosen most (from the yield version's
long test, results/c51_yield_enccheck.csv), both solvers, every form:
  594cbb06 circuit-debugging (MaxACDC; 216,000 plain), 26017451 SeanSafarpour (MaxACDC; plain, sequential counter and
  totalizer), 534775ad random-maxcut (MaxACDC; plain and totalizer), 9e35d5b7 kbtree (MaxACDC; plain and sequential
  counter), 6ab5b1a9 ramsey-numbers (WMaxACDC; the slow weighted one), a9c98e11 highschool-timetabling (WMaxACDC;
  totalizer), bf916f1f relational-inference (WMaxACDC; plain and totalizer).
The debug builds before (results/raw/c51_form_check/*, saved before the change) and after write, with the default
switches and -acdc-encode-dump, the same clauses, the same other dump lines in the same order, and the same summary but
for the search's counters (as tools/analysis/c51_chain_check.py, whose functions this uses). The debug builds after the
change also check every constraint's counts against the counts until C51 (an assertion). Rows go to
results/c51_form_check.csv, outputs to results/raw/c51_form_check/.
"""
import argparse
import csv
import json
import sys
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c35_enccheck as E  # noqa: E402
import c51_chain_check as K  # noqa: E402

RES = D.RES
K.RAW = RES / "raw" / "c51_form_check"
K.OUT = RES / "c51_form_check.csv"
K.TMP = K.TMP.parent / "c51_form_tmp"
K.OLD = {"maxacdc": K.RAW / "maxacdc_7784d7e34465", "wmaxacdc": K.RAW / "wmaxacdc_f75ac8c03c6c"}
HASHES = ["594cbb06", "26017451", "534775ad", "9e35d5b7", "6ab5b1a9", "a9c98e11", "bf916f1f"]


def instances():
    rows = {}
    for r in csv.DictReader(open(RES / "c51_yield_enccheck.csv")):
        for h in HASHES:
            if r["hash"].startswith(h):
                rows[h] = r
    missing = [h for h in HASHES if h not in rows]
    if missing:
        sys.exit(f"not in the yield version's long test: {missing}")
    return [rows[h] for h in HASHES]


def do_run(a):
    K.RAW.mkdir(parents=True, exist_ok=True)
    D.check_label(K.RAW, dict(old={s: D.sha(p) for s, p in K.OLD.items()}, new={s: D.sha(p) for s, p in K.NEW.items()},
                              flags=E.DEFAULT, limits=K.LIMITS, hashes=HASHES))
    rows = []
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for fut in as_completed([ex.submit(K.task, j) for j in instances()]):
            row = fut.result()
            js = json.loads(open(K.RAW / row["kind"] / f"{row['hash']}.new.txt").read().split("c acdc-encode ")[-1]
                            .splitlines()[0]) if row["result"] == "same" else {}
            row["chains"] = f"plain {js.get('form_plain', '')}, seq {js.get('form_seq', '')}, gte {js.get('form_gte', '')}"
            rows.append(row)
            print(f"  {row['family'][:30]:30s} {row['result']} {row.get('detail', '')[:200]} ({row['chains']})", flush=True)
    with open(K.OUT, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=K.FIELDS, extrasaction="ignore")
        w.writeheader()
        w.writerows(rows)
    return do_report(a)


def do_report(a):
    rows = list(csv.DictReader(open(K.OUT)))
    by = defaultdict(int)
    for r in rows:
        by[r["result"]] += 1
    print(f"{len(rows)} files: {dict(by)}")
    for r in rows:
        print(f"  {r['family']} {r['kind']} {r['hash'][:8]}: {r['result']} {r['detail'][:200]} ({r['chains']})")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("--jobs", type=int, default=4)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
