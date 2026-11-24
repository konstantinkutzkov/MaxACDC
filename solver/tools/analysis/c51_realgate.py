#!/usr/bin/env python3
"""C51 (24 Nov): the gate's checks on real files, for the paths that the fuzzers' small formulas do not reach.

    python3 -I tools/analysis/c51_realgate.py run [--jobs 6]
    python3 -I tools/analysis/c51_realgate.py accept      # the current debug builds become the reference

The user, 24 Nov: "Yes, start with the three items". The gate's fuzzers and encoder tests run small random formulas,
where a phase of escape tests has fewer than 257 tests (no switch to the list's order), no refuted escape reaches a
later round (no records) and no hard clause is long enough for the chains of real files. These checks run real files
for those paths with the current debug builds, against a reference: the debug builds of the last accepted version
(results/raw/gate_ref/, set by `accept`; first the builds of commit ebbc27f):
  - records and switch: the 60 smallest instances with two rounds or more and escapes left out in the last round
    (tools/analysis/c51_switch_check.py's sample): the encoder's lines must equal the reference's, and with the net
    at a third of the reference's ticks every escape left out must be refuted by unit propagation;
  - chains: one file per family whose encodings use chains (tools/analysis/c51_chain_check.py's sample, 35 files);
  - forms: the seven counting-heavy files of tools/analysis/c51_form_check.py, every form in both solvers.
The debug builds also check every form choice's counts against the counts until C51 (an assertion), on all these files.
A difference is not always an error: a change that is meant to alter the encoding shows here, and after it is checked
the reference is replaced with `accept`. The exit code is 1 when any file differs or a check fails. Rows go to
results/raw/c51_realgate/realgate.csv (not committed; the gate's log records the result).
"""
import argparse
import csv
import json
import shutil
import sys
from collections import Counter
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c46_check as C46  # noqa: E402
import c51_chain_check as K  # noqa: E402
import c51_form_check as F  # noqa: E402
import c51_switch_check as SW  # noqa: E402

RES = D.RES
REF = RES / "raw" / "gate_ref"
RAW = RES / "raw" / "c51_realgate"
OUT = RAW / "realgate.csv"
NEW = {s: C46.SIMP[s] / s for s in ("maxacdc", "wmaxacdc")}


def reference():
    m = json.loads((REF / "manifest.json").read_text())
    return {s: REF / m[s] for s in ("maxacdc", "wmaxacdc")}


def do_accept(a):
    REF.mkdir(parents=True, exist_ok=True)
    m = {}
    for s, src in NEW.items():
        name = f"{s}_debug_{D.sha(src)}"
        shutil.copy2(src, REF / name)
        m[s] = name
    (REF / "manifest.json").write_text(json.dumps(m, indent=1) + "\n")
    print(f"reference: {m}")
    return 0


def do_run(a):
    old = reference()
    RAW.mkdir(parents=True, exist_ok=True)
    jobs = []
    # records and switch: c51_switch_check's task (identity, then the net and the refutations)
    SW.OLD, SW.NEW, SW.RAW, SW.TMP = old, NEW, RAW / "switch", SW.TMP.parent / "c51_realgate_tmp"
    for r in SW.instances(60, 20):
        jobs.append(("switch", SW.task, r))
    # chains and forms: c51_chain_check's task (identity)
    K.OLD, K.NEW, K.RAW, K.TMP = old, NEW, RAW / "chains", K.TMP.parent / "c51_realgate_tmp"
    seen = set()
    for r in K.instances(10) + F.instances():
        if r["hash"] not in seen:
            seen.add(r["hash"])
            jobs.append(("chains+forms", K.task, r))
    rows = []
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        futs = {ex.submit(fn, r): part for part, fn, r in jobs}
        for fut in as_completed(futs):
            row = fut.result()
            row["part"] = futs[fut]
            res = row.get("identity", row.get("result"))
            net = row.get("net_result", "ok")
            row["verdict"] = "ok" if res in ("same", "stopped") and net == "ok" else "FAIL"
            rows.append(row)
            if row["verdict"] != "ok":
                print(f"  FAIL {row['part']} {row['family'][:30]} {row['hash'][:8]}: {res} {row.get('detail', '')[:160]} "
                      f"net: {net}", flush=True)
    keys = ["part", "family", "kind", "hash", "verdict", "identity", "result", "net_result", "detail"]
    with open(OUT, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=keys, extrasaction="ignore")
        w.writeheader()
        w.writerows(rows)
    c = Counter((r["part"], r["verdict"]) for r in rows)
    print(f"real files: {len(rows)}; {dict(c)}; reference {', '.join(p.name for p in old.values())}")
    return 0 if all(r["verdict"] == "ok" for r in rows) else 1


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("--jobs", type=int, default=6)
    sub.add_parser("accept")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "accept": do_accept}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
