#!/usr/bin/env python3
"""C49, open point 1 (23 Nov): the old gains with the current code, (W)MaxACDC only.

    python3 -I tools/analysis/c49_gains.py list
    python3 -I tools/analysis/c49_gains.py run [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c49_gains.py report

The user, 23 Nov: "Create a sample first that will take something like 1-2 hours", then "Run the sample only for
(W)MaxACDC if we indeed have time and memory for (W)MaxCDCL". The question: on the known instances where MaxACDC and
WMaxACDC gained against MaxCDCL and WMaxCDCL, does the current code (C43 to C47 came after those runs; release builds)
still take about the old time, and does its peak memory stay close to (W)MaxCDCL's over whole runs? Before C46,
WMaxACDC needed up to 5.2 times WMaxCDCL's memory on mpe; after it, memory was measured in 20-second runs only.

The sample: the instances of three earlier batches that one of the two solvers solved, one of them in more than 5 s,
losses included:
  spin   MaxACDC, the 6-regular spin glasses of C35's 5-minute screen (results/c35_screen.csv): the ten HanLin tori and
         t5pm3-7777 (11)
  ising  WMaxACDC, Biq Mac's Ising set in C41's 5-minute screen (results/c41_screen.csv): the six chains of 100 spins,
         t2g20 (3), t3g5 (3) and t3g6_5555 (13)
  mpe    WMaxACDC, the networks it solved in C43's 20-minute runs, seed 1 (results/c43_mpe_seeds.csv: 7, among them
         C35's six; results/c43_mpe_dense.csv: 26)
(W)MaxCDCL is not run. Its code path has not changed since those runs, each of which recorded its CPU time and peak
memory, and a release build uses the same memory as a debug build within a few percent (C45: median ratio 1.005).
Its reference is its run in the same batch, or, where that one did not finish, its run in the longer batch on the
same instance (results/c35_hour.csv; results/c07_hour.csv, WMaxCDCL 2026 itself as in C07's screen;
results/c44_mpe_long.csv, seed 1).
Runs: the release builds of C47's runs (C47 leaves the default unchanged), frozen by checksum in
results/raw/c49_gains/; MaxACDC's default switches, the old runs' switches; seed 1; a limit of twice the old run's CPU
time, at least 60 s; 6 at a time; WMaxACDC writes to a pseudo-terminal (c19_dev.run_one). Recorded per run
(results/c49_gains.csv; outputs in results/raw/c49_gains/out/, not committed): the outcome, CPU time, conflicts,
peak memory, the best cost, the lower bound, the encoder's summary. Runs already in the file are not repeated.

report, per instance: the old run's outcome, conflicts, time and memory; the new run's; whether the search is the
same (the same conflicts and outcome, for a solved old run); the old and the new time and memory against
(W)MaxCDCL's reference. Per set: the instances solved, the searches unchanged, the geometric mean of the time ratios
to (W)MaxCDCL where both solve, and the median and largest memory ratios.
"""
import argparse
import csv
import math
import shutil
import statistics as st
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c35_enccheck as E  # noqa: E402
import c46_check as C46  # noqa: E402

RES = D.RES
LABEL = "c49_gains"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
SEED, MIN_LIMIT, FACTOR = 1, 60, 2
SIMP = {"maxacdc": D.SOLVER / "maxacdc" / "code" / "simp", "wmaxacdc": D.SOLVER / "wmaxacdc" / "code" / "simp"}
WANT = {"maxacdc": "3fa7877a05ad", "wmaxacdc": "9d500a33d81d"}  # the release builds of C47's runs
FLAGS = E.DEFAULT
PTY = {"maxacdc": False, "wmaxacdc": True}
SETS = None  # --sets: only these sets of the sample
SPIN = [f"spinglass5_{k}.pm3.wcnf" for k in range(1, 11)] + ["t5pm3-7777.spn.wcnf"]
ISING = ([f"ising{c}-100_{s}" for c in ("2.5", "3.0") for s in ("5555", "6666", "7777")]
         + [f"t2g20_{s}" for s in ("5555", "6666", "7777")] + [f"t3g5_{s}" for s in ("5555", "6666", "7777")]
         + ["t3g6_5555"])
FIELDS = D.FIELDS + ["set", "solver", "file", "lb_trace", "enc", "model_error"]


def rows(name):
    return list(csv.DictReader(open(RES / f"{name}.csv")))


def path_of(r):
    return r.get("file") or r["instance"]


def index(name, config, seed=None):
    """file -> row of one configuration in an earlier batch."""
    return {path_of(r): r for r in rows(name) if r["config"] == config and (seed is None or int(r["seed"]) == seed)}


def ok(r):
    return r is not None and r["status"] == "ok"


def sample():
    """[(set, solver, file, old, base)]: old is (W)MaxACDC's earlier run, base (W)MaxCDCL's reference."""
    out = []
    old, base, long_ = index("c35_screen", "maxacdc"), index("c35_screen", "maxcdcl"), index("c35_hour", "maxcdcl")
    for f, r in sorted(old.items()):
        if Path(f).name in SPIN:
            b = base[f] if ok(base[f]) else long_.get(f, base[f])
            out.append(("spin", "maxacdc", f, r, b))
    old, base, long_ = index("c41_screen", "wmaxacdc"), index("c07_screen", "wmaxcdcl"), index("c07_hour", "wmaxcdcl")
    for f, r in sorted(old.items()):
        if r["instance"] in ISING:
            b = base[f] if ok(base[f]) else long_.get(f, base[f])
            out.append(("ising", "wmaxacdc", f, r, b))
    long_ = index("c44_mpe_long", "wmaxcdcl", 1)
    for name in ("c43_mpe_seeds", "c43_mpe_dense"):
        old, base = index(name, "wmaxacdc", 1), index(name, "wmaxcdcl", 1)
        for f, r in sorted(old.items()):
            if ok(r):
                b = base[f] if ok(base[f]) else long_.get(f, base[f])
                out.append(("mpe", "wmaxacdc", f, r, b))
    n = {s: sum(1 for x in out if x[0] == s) for s in ("spin", "ising", "mpe")}
    if n != {"spin": 11, "ising": 13, "mpe": 33}:
        sys.exit(f"the sample has {n}, not 11, 13 and 33 instances")
    return [x for x in out if SETS is None or x[0] in SETS]


def limit_of(old):
    return max(MIN_LIMIT, math.ceil(FACTOR * float(old["user"])))


def frozen():
    out = {}
    RAW.mkdir(parents=True, exist_ok=True)
    for solver, simp in SIMP.items():
        src = simp / f"{solver}_release"
        dst = RAW / f"{solver}_release_{WANT[solver]}"
        if not dst.exists():
            if D.sha(src) != WANT[solver]:
                sys.exit(f"{src} is {D.sha(src)}, not C47's release build {WANT[solver]}")
            shutil.copy2(src, dst)
        if D.sha(dst) != WANT[solver]:
            sys.exit(f"{dst} is {D.sha(dst)}, not {WANT[solver]}")
        out[solver] = dst
    return out


def load():
    return {r["file"]: r for r in csv.DictReader(open(OUT_CSV))} if OUT_CSV.exists() else {}


def do_list(a):
    smp = sample()
    missing = [(s, f) for s, _, f, _, b in smp if not (b.get("user") and b.get("rss"))]
    print(f"{len(smp)} instances; (W)MaxCDCL's reference without time or memory: {missing or 'none'}")
    for s in ("spin", "ising", "mpe"):
        xs = [x for x in smp if x[0] == s]
        exp = sum(float(o["user"]) for _, _, _, o, _ in xs)
        mx = sum(limit_of(o) for _, _, _, o, _ in xs)
        unsolved_base = sum(not ok(b) for *_, b in xs)
        print(f"  {s:6s} {len(xs):3d} instances; old (W)MaxACDC time {exp:7.0f} s, limits {mx:7.0f} s; "
              f"(W)MaxCDCL's reference unsolved: {unsolved_base}")
    exp = sum(float(o["user"]) for *_, o, _ in smp)
    mx = sum(limit_of(o) for *_, o, _ in smp)
    print(f"CPU: {exp / 3600:.1f} h as before, at most {mx / 3600:.1f} h; with 6 at a time about "
          f"{exp / 6 / 60:.0f} minutes, at most {mx / 6 / 60:.0f}")
    return 0


def task(bins, cm, j):
    s, solver, f, old, _ = j
    sub = RAW / "out" / s
    sub.mkdir(parents=True, exist_ok=True)
    lim = limit_of(old)
    base = dict(group=LABEL, family=old.get("family", ""), instance=Path(f).name, config="default", seed=SEED,
                limit=lim, binary_sha=WANT[solver], commit=cm, set=s, solver=solver, file=f)
    try:
        row = D.run_one(bins[solver], f, FLAGS, SEED, lim, sub, pty_stdout=PTY[solver])
    except Exception as e:  # recorded, so that one failing run does not stop the batch
        row = dict(status=f"error {type(e).__name__}: {e}"[:200])
    row.update(base)
    return row


def do_run(a):
    bins = frozen()
    smp = sample()
    D.check_label(RAW, dict(binaries=WANT, flags=FLAGS, seed=SEED, factor=FACTOR, min_limit=MIN_LIMIT, pty=PTY,
                            files=[f for _, _, f, _, _ in smp]))
    done = load()
    # the longest first, so that the batch does not end with one long run alone
    todo = sorted([x for x in smp if x[2] not in done], key=lambda x: -float(x[3]["user"]))
    print(f"{len(todo)} runs ({', '.join(b.name for b in bins.values())}), seed {SEED}, limit {FACTOR} times the old "
          f"time (at least {MIN_LIMIT} s), up to {a.jobs} at a time ({time.strftime('%Y-%m-%d %H:%M:%S')})", flush=True)
    P.wait_for_load(a.max_load)
    cm = D.commit()
    k = [0]

    def cb(row):
        k[0] += 1
        D.append(OUT_CSV, [row], FIELDS)
        print(f"  {k[0]}/{len(todo)} {row['set']:5s} {row['instance'][:34]:34s} {row['status']:8s} "
              f"{float(row.get('user') or 0):7.1f} s (limit {row['limit']}), {int(row.get('rss') or 0) / 2**20:6.0f} MiB, "
              f"conflicts {row.get('conflicts', '')} ({time.strftime('%H:%M:%S')})", flush=True)

    C46.pool(todo, lambda j: task(bins, cm, j), a.jobs, cb)
    print(f"run ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


# --- report ---------------------------------------------------------------------------------------------------------

def num(r, k):
    return float(r[k]) if r and r.get(k) not in (None, "") else math.nan


def gmean(xs):
    xs = [x for x in xs if x > 0 and math.isfinite(x)]
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else math.nan


def do_report(a):
    smp, new = sample(), load()
    print(f"{len(new)} of {len(smp)} runs done\n")
    print("| set | instance | old: outcome, s, conflicts, MiB | new: outcome, s, conflicts, MiB | same search | "
          "(W)MaxCDCL: s, MiB | time / (W)MaxCDCL: old, new | memory / (W)MaxCDCL: old, new |")
    print("|---|---|---|---|---|---|---|---|")
    per = {}
    for s, solver, f, old, b in smp:
        r = new.get(f)
        if r is None:
            continue
        same = ("yes" if r["conflicts"] == old["conflicts"] and r["status"] == old["status"] else "no") if ok(old) \
            else "-"
        bt = num(b, "user") if ok(b) else math.nan
        to = num(old, "user") / bt if ok(old) else math.nan
        tn = num(r, "user") / bt if ok(r) else math.nan
        mo, mn = num(old, "rss") / num(b, "rss"), num(r, "rss") / num(b, "rss")
        per.setdefault(s, []).append(dict(old=ok(old), new=ok(r), base=ok(b), same=same, to=to, tn=tn, mo=mo, mn=mn))
        print(f"| {s} | {Path(f).name.replace('.wcnf', '')[:30]} | {old['status']}, {num(old, 'user'):.1f}, "
              f"{old['conflicts']}, {num(old, 'rss') / 2**20:.0f} | {r['status']}, {num(r, 'user'):.1f}, {r['conflicts']}, "
              f"{num(r, 'rss') / 2**20:.0f} | {same} | {b['status'] if not ok(b) else ''}{num(b, 'user'):.1f}, "
              f"{num(b, 'rss') / 2**20:.0f} | {to:.2f}, {tn:.2f} | {mo:.2f}, {mn:.2f} |")
    print("\n| set | instances | solved: old, new | same search | time / (W)MaxCDCL where both solve: old, new "
          "(geometric means) | memory / (W)MaxCDCL: old median, largest; new median, largest |")
    print("|---|---:|---|---|---|---|")
    for s, xs in per.items():
        both_o = [x["to"] for x in xs if x["old"] and x["base"]]
        both_n = [x["tn"] for x in xs if x["new"] and x["base"]]
        mo, mn = [x["mo"] for x in xs], [x["mn"] for x in xs]
        print(f"| {s} | {len(xs)} | {sum(x['old'] for x in xs)}, {sum(x['new'] for x in xs)} | "
              f"{sum(x['same'] == 'yes' for x in xs)} of {sum(x['same'] != '-' for x in xs)} | "
              f"{gmean(both_o):.2f} ({len(both_o)}), {gmean(both_n):.2f} ({len(both_n)}) | "
              f"{st.median(mo):.2f}, {max(mo):.2f}; {st.median(mn):.2f}, {max(mn):.2f} |")
    bad = [r for r in new.values() if r["status"] not in ("ok", "timeout")]
    for r in bad:
        print(f"  another outcome: {r['set']} {r['instance']}: {r['status']} (exit {r['exit_code']}) "
              f"{r.get('model_error', '')}")
    return 0


def main(argv):
    global LABEL, OUT_CSV, RAW, WANT, SETS
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    li = sub.add_parser("list")
    r = sub.add_parser("run")
    r.add_argument("--jobs", type=int, default=6)
    r.add_argument("--max-load", type=float, default=4.0)
    rp = sub.add_parser("report")
    # C51 (24 Nov): the sample again with later builds, under their own label (the user: "Yes", to running the 33 mpe
    # networks again after the escape tests' random order changed the order of the propagations)
    for s in (li, r, rp):
        s.add_argument("--label", default=LABEL)
        s.add_argument("--current", action="store_true", help="the release builds in the source folders now")
        s.add_argument("--sets", default="", help="comma-separated: spin, ising, mpe")
    a = ap.parse_args(argv[1:])
    if getattr(a, "label", None):
        LABEL, OUT_CSV, RAW = a.label, RES / f"{a.label}.csv", RES / "raw" / a.label
        if a.current:
            WANT = {s: D.sha(SIMP[s] / f"{s}_release") for s in SIMP}
        SETS = set(a.sets.split(",")) if a.sets else None
    return {"list": do_list, "run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
