#!/usr/bin/env python3
"""C51 (23 Nov): C49's encoder check again, with the escape tests bounded, on all 707 instances.

    python3 -I tools/analysis/c51_enccheck.py list
    python3 -I tools/analysis/c51_enccheck.py run [--max-load 4]
    python3 -I tools/analysis/c51_enccheck.py report

The user, 23 Nov: "Why not try to fix something and then run a long test again?" C51 bounds the work of the
encoder's escape tests (both encoders; -acdc-esc-ticks, default 10^8 propagation ticks). The test: C49's encoder check
(tools/analysis/c49_enccheck.py: the same runs, limits and records) with the release builds after C51, on every
instance of C49's lists, the 33 larger files included (the user: "OK, you can run the encoder on all 707
instances"). The runs go in three phases by the file's text: at most 200 MiB, 6 at a time; up to 1 GiB, 3 at a time;
larger (up to 6.5 GiB and 302 million clauses), one at a time. A guard stops a run whose processes hold more than
GUARD_MIB of memory (the machine has 36 GB), recorded as status "memory guard".

report: as C49's, with the encoder's time and the instances not reaching the search against C49's check
(results/c49_enccheck.csv) where both ran.

Labels: c51_enccheck (23 Nov, the gate rule with the 10^9-tick net); c51_yield_enccheck (24 Nov, the random order
with the yield stop: "You choose the seed and run the simpler version"); c51_switch_enccheck (24 Nov, the switch to the
list's order and the records of refuted escapes: "Yes, implement both"), on the instances where the yield version's run
reached the net (run --only-net-of c51_yield_enccheck; report --against c51_yield_enccheck).
"""
import argparse
import csv
import json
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
import c19_progress as P  # noqa: E402
import c46_check as C46  # noqa: E402
import c49_enccheck as B  # noqa: E402

LABEL = "c51_enccheck"
B.OUT_CSV = D.RES / f"{LABEL}.csv"
B.RAW = D.RES / "raw" / LABEL
B.TMP = B.TMP.parent / "c51_enccheck_tmp"
PHASES = [(200, 6), (1024, 3), (10**9, 1)]  # (largest text in MiB, runs at a time)
GUARD_MIB = 28000


def want():
    """The release builds after C51, frozen by checksum."""
    return {s: D.sha(B.SIMP[s] / f"{s}_release") for s in B.SIMP}


def rss_of_group(pgid):
    out = subprocess.run(["ps", "-ax", "-o", "pgid=,rss="], capture_output=True, text=True).stdout
    return sum(int(r) for g, r in (ln.split() for ln in out.splitlines() if ln.strip()) if int(g) == pgid) * 1024


def run_guarded(binary, path, flags, seed, limit, raw_dir):
    """c19_dev.run_one without the o-line stamps, with the memory guard."""
    cmd = ["/usr/bin/time", "-l", str(binary)] + flags + [f"-rnd-seed={seed}", f"-cpu-lim={limit}", str(D.REPO / path)]
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, start_new_session=True)
    hit = []
    done = threading.Event()

    def guard():
        while not done.wait(1.0):
            try:
                if rss_of_group(proc.pid) > GUARD_MIB * 2**20:
                    hit.append(1)
                    os.killpg(proc.pid, signal.SIGKILL)
                    return
            except (ProcessLookupError, ValueError):
                return

    th = threading.Thread(target=guard, daemon=True)
    th.start()
    try:
        stdout, stderr = proc.communicate(timeout=2 * limit + 600)
    except subprocess.TimeoutExpired:
        os.killpg(proc.pid, signal.SIGKILL)
        stdout, stderr = proc.communicate()
    done.set()
    (raw_dir / D.raw_name(path, seed)).write_text(stdout)
    row = D.g.parse_run(stdout, stderr)
    row["exit_code"] = proc.returncode
    if row.get("status") == "ok" and proc.returncode != 30:
        row["status"] = f"exit{proc.returncode}"
    elif row.get("status") == "no answer" and "INTERRUPTED" in stdout:
        row["status"] = "timeout"
    if hit:
        row["status"] = "memory guard"
    if row.get("status") == "ok":
        row["model_error"] = D.check_model(path, stdout)
        if row["model_error"]:
            row["status"] = "badmodel"
    return row


def do_list(a):
    small, large = B.jobs(10**9)
    jobs = small + large
    lo = 0
    for top, n in PHASES:
        xs = [j for j in jobs if lo * 2**20 < j["text_bytes"] <= top * 2**20]
        lo = top
        print(f"  text up to {top} MiB: {len(xs)} runs, {n} at a time")
    print(f"binaries after C51: {want()}")
    return 0


def do_run(a):
    B.WANT = want()
    B.D.run_one = lambda binary, path, flags, seed, limit, raw_dir, pty_stdout=False: run_guarded(
        binary, path, flags, seed, limit, raw_dir)
    bins = B.frozen()
    small, large = B.jobs(10**9)
    jobs = sorted(small + large, key=lambda j: -j["text_bytes"])
    if a.only_net_of:  # 24 Nov: the instances where that label's run reached the net (esc_skipped > 0)
        sel = {(r["kind"], r["hash"]) for r in csv.DictReader(open(D.RES / f"{a.only_net_of}.csv"))
               if r["enc"] and json.loads(r["enc"]).get("esc_skipped", 0) > 0}
        jobs = [j for j in jobs if (j["kind"], j["hash"]) in sel]
    D.check_label(B.RAW, dict(binaries=B.WANT, flags=B.FLAGS, seed=B.SEED, limits=B.LIMITS, lists=D.sha(B.LISTS),
                              phases=PHASES, guard_mib=GUARD_MIB, only_net_of=a.only_net_of))
    done = B.load()
    print(f"{len(jobs) - len(done)} runs to make ({B.WANT}), limits {B.LIMITS} s, phases {PHASES} "
          f"({time.strftime('%Y-%m-%d %H:%M:%S')})", flush=True)
    k = [0]

    def cb(row):
        k[0] += 1
        D.append(B.OUT_CSV, [row], B.FIELDS)
        if k[0] % 25 == 0 or row["status"] not in ("ok", "timeout") or row.get("rounds") in ("", 0, "0"):
            print(f"  {k[0]} {row['list']:8s} {row['kind']:10s} {row['family'][:24]:24s} {row['status']:12s} limit "
                  f"{row.get('limit', '')}, rounds {row.get('rounds', '')}, encoder {row.get('time', '')} s, "
                  f"{int(row.get('rss') or 0) / 2**20:6.0f} MiB ({time.strftime('%H:%M:%S')})", flush=True)

    lo = 0
    for top, n in PHASES:
        todo = [j for j in jobs if lo * 2**20 < j["text_bytes"] <= top * 2**20 and (j["kind"], j["hash"]) not in done]
        lo = top
        if not todo:
            continue
        P.wait_for_load(a.max_load)
        print(f"phase: text up to {top} MiB, {len(todo)} runs, {n} at a time ({time.strftime('%H:%M:%S')})", flush=True)
        C46.pool(todo, lambda j: B.task(bins, j), n, cb)
    print(f"run ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


def do_report(a):
    B.do_report(a)
    old = {(r["kind"], r["hash"]): r for r in csv.DictReader(open(D.RES / f"{a.against}.csv"))}
    new = B.load()
    both = [(old[k], new[k]) for k in new if k in old]
    ran = lambda r: r["rounds"] not in ("", "0")  # noqa: E731
    t = lambda r: float(r["time"]) if ran(r) and r["time"] != "" else float("nan")  # noqa: E731
    print(f"\nagainst {a.against} ({len(both)} instances in both):")
    print(f"  encoder reached: before {sum(ran(o) for o, _ in both)}, now {sum(ran(n) for _, n in both)}")
    for x in (1, 5, 30):
        print(f"  encoder time above {x} s: before {sum(t(o) > x for o, _ in both)}, now {sum(t(n) > x for _, n in both)}")
    reached = sum(1 for r in new.values() if re.search(r'"esc_skipped": [1-9]', r["enc"] or ""))
    print(f"  bound reached (esc_skipped > 0): {reached}")
    js = lambda r: json.loads(r["enc"]) if r["enc"] else {}  # noqa: E731
    pairs = [(js(o), js(n)) for o, n in both if js(o) and js(n)]
    if pairs and "esc_ticks" in pairs[0][0]:  # 24 Nov: the tests' work and results against a version with the ticks
        def med(xs):
            xs = sorted(xs)
            return xs[len(xs) // 2] if xs else float("nan")
        g = lambda e, k: e.get(k, 0)  # noqa: E731
        print(f"  encoder s, median: before {med([float(o['time']) for o, _ in pairs]):.2f}, "
              f"now {med([float(n['time']) for _, n in pairs]):.2f}")
        tt = [(float(o["time"]) / (o["esc_ticks"] / 1e9), float(n["time"]) / (n["esc_ticks"] / 1e9))
              for o, n in pairs if o["esc_ticks"] >= 10**8 and n["esc_ticks"] >= 10**8]
        print(f"  encoder s per 10^9 ticks (both >= 10^8 ticks, {len(tt)}): before {med([x for x, _ in tt]):.1f}, "
              f"now {med([y for _, y in tt]):.1f}")
        for k in ("esc_units", "esc_dead", "esc_tests", "esc_carried", "esc_switches", "esc_stops"):
            print(f"  {k}: before {sum(g(o, k) for o, _ in pairs):,}, now {sum(g(n, k) for _, n in pairs):,}")
        print(f"  net reached: before {sum(g(o, 'esc_skipped') > 0 for o, _ in pairs)}, "
              f"now {sum(g(n, 'esc_skipped') > 0 for _, n in pairs)}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    li = sub.add_parser("list")
    r = sub.add_parser("run")
    r.add_argument("--max-load", type=float, default=4.0)
    rp = sub.add_parser("report")
    for s in (li, r, rp):  # 24 Nov: the yield version runs under its own label
        s.add_argument("--label", default=LABEL)
    r.add_argument("--only-net-of", default="")  # 24 Nov: the instances where that label's run reached the net
    rp.add_argument("--against", default="c49_enccheck")
    a = ap.parse_args(argv[1:])
    if getattr(a, "label", None):
        B.OUT_CSV = D.RES / f"{a.label}.csv"
        B.RAW = D.RES / "raw" / a.label
        B.TMP = B.TMP.parent / f"{a.label}_tmp"
    return {"list": do_list, "run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
