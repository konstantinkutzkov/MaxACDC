#!/usr/bin/env python3
"""C51 (24 Nov): where the encoder's time goes, stage by stage, on four slow files of different kinds.

    python3 -I tools/analysis/c51_stage_times.py run [--hashes e7651e7a,0e75dac0,6ab5b1a9,1198839e]
    python3 -I tools/analysis/c51_stage_times.py report

The user, 24 Nov: "Yes, add the timings and run the four files". Both encoders print, when they end, the CPU time of
each stage summed over the rounds (c acdc-time: copies, candidates, tests, finish, units, select, escapes, constraints,
inline, flush, rest; core/AcdcEncode.cc). One file per kind of slow encoder in the yield version's long test
(results/c51_yield_enccheck.csv):
  e7651e7a circuit-debugging, 15 MiB, no hard clauses, 8 rounds, 44.2 s (MaxACDC);
  0e75dac0 phylogenetic-trees, 552 MiB, 2 rounds, 15.8 s, no counting constraints (MaxACDC);
  6ab5b1a9 ramsey-numbers, a tiny weighted formula, 3.2 s (WMaxACDC);
  1198839e maximum-colorful-subtree, 211 rounds, 20.7 s, no escape removed (WMaxACDC).
Each runs once with its solver's release build, the default switches and seed 1, one at a time, and is stopped as soon as
the encoder has printed its times (the search is not needed). Rows go to results/c51_stage_times.csv, outputs to
results/raw/c51_stage_times/.
"""
import argparse
import csv
import os
import re
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c35_enccheck as E  # noqa: E402
import c49_enccheck as B  # noqa: E402

RES = D.RES
RAW = RES / "raw" / "c51_stage_times"
OUT = RES / "c51_stage_times.csv"
TMP = B.TMP.parent / "c51_stage_tmp"
BIN = {"unweighted": D.SOLVER / "maxacdc" / "code" / "simp" / "maxacdc_release",
       "weighted": D.SOLVER / "wmaxacdc" / "code" / "simp" / "wmaxacdc_release"}
STAGES = ["copies", "candidates", "tests", "finish", "units", "select", "escapes", "constraints", "inline", "flush",
          "rest", "total"]
FIELDS = ["hash", "family", "kind", "binary_sha", "text_mib", "wall_start", "wall_end", "rounds"] + STAGES + ["status"]


def run_one(binary, path, stem, limit=900):
    cmd = [str(binary)] + E.DEFAULT + ["-rnd-seed=1", f"-cpu-lim={limit}", str(path)]
    t0 = time.monotonic()
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace",
                            start_new_session=True, bufsize=1)
    lines, stamps, done = [], {}, threading.Event()

    def watchdog():
        if not done.wait(2 * limit):
            os.killpg(proc.pid, signal.SIGKILL)

    threading.Thread(target=watchdog, daemon=True).start()
    for ln in proc.stdout:
        lines.append(ln)
        if ln.startswith("c acdc-mem encoder start"):
            stamps["start"] = time.monotonic() - t0
        elif ln.startswith("c acdc-time "):
            stamps["times"] = ln.strip()
        elif ln.startswith("c acdc-mem encoder end"):
            stamps["end"] = time.monotonic() - t0
            break  # the encoder is done: the search is not needed
    done.set()
    try:
        os.killpg(proc.pid, signal.SIGKILL)
    except ProcessLookupError:
        pass
    proc.wait()
    (RAW / f"{stem}.out").write_text("".join(lines))
    return stamps


def do_run(a):
    RAW.mkdir(parents=True, exist_ok=True)
    TMP.mkdir(parents=True, exist_ok=True)
    lists = list(csv.DictReader(open(RES / "c49_lists.csv")))
    rows = list(csv.DictReader(open(OUT))) if OUT.exists() else []
    import c19_progress as P  # noqa: E402
    for hp in a.hashes.split(","):
        inst = [r for r in lists if r["hash"].startswith(hp)]
        if len(inst) != 1:
            sys.exit(f"{len(inst)} instances with a hash starting {hp}")
        inst = inst[0]
        binary = BIN[inst["kind"]]
        path = TMP / f"{inst['hash']}.wcnf"
        with open(path, "wb") as fh:
            subprocess.run(["xz", "-dc", str(D.REPO / inst["file"])], stdout=fh, check=True)
        try:
            P.wait_for_load(a.max_load)
            print(f"{inst['family']} {hp} ({time.strftime('%H:%M:%S')})", flush=True)
            st = run_one(binary, path, f"{inst['hash'][:12]}.{D.sha(binary)}")
            row = dict(hash=inst["hash"], family=inst["family"], kind=inst["kind"], binary_sha=D.sha(binary),
                       text_mib=round(path.stat().st_size / 2**20), wall_start=f"{st.get('start', 0):.1f}",
                       wall_end=f"{st.get('end', 0):.1f}", status="ok" if "times" in st else "no times")
            if "times" in st:
                f = st["times"].split()[2:]
                vals = dict(zip(f[0::2], f[1::2]))
                row.update({k: vals.get(k, "") for k in STAGES}, rounds=vals.get("rounds", ""))
            rows.append(row)
            print("  " + (st.get("times", "no times")), flush=True)
        finally:
            path.unlink()
        with open(OUT, "w", newline="") as fh:
            w = csv.DictWriter(fh, fieldnames=FIELDS, extrasaction="ignore")
            w.writeheader()
            w.writerows(rows)
    return do_report(a)


def do_report(a):
    rows = list(csv.DictReader(open(OUT)))
    print("| file | rounds | parse to encoder (wall s) | " + " | ".join(STAGES) + " |")
    print("|---|---:|---:|" + "---:|" * len(STAGES))
    for r in rows:
        print(f"| {r['family']} ({r['text_mib']} MiB) | {r['rounds']} | {r['wall_start']} | "
              + " | ".join(r[k] for k in STAGES) + " |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("--hashes", default="e7651e7a,0e75dac0,6ab5b1a9,1198839e")
    r.add_argument("--max-load", type=float, default=4.0)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
