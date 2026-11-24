#!/usr/bin/env python3
"""C47, step 2, part 3 (23 Nov): timed runs of the new budget and of the identical clauses written once.

    python3 -I tools/analysis/c47_runs.py list
    python3 -I tools/analysis/c47_runs.py run [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c47_runs.py report

The user, 23 Nov: "Yes, start the timed runs" (PLAN.md, C47, step 2). The question: should -acdc-budget-measure=1
-acdc-dedup join the default before C49? With the two switches the budget counts the clauses and literals a constraint
adds after the inlining, and each identical clause is written once (tools/analysis/c47_check.py). Do they solve as
many instances as today's default, in less or equal time and memory, and how do both compare with MaxCDCL or WMaxCDCL?

Instances: the families of C35's encoder check (tools/analysis/c35_enccheck.py) where the two switches change the
encoding. Every file of set-covering (55) and kbtree (54), with MaxACDC; of qcp (25), drmx-atmostk (36) and
drmx-cryptogen (40), with WMaxACDC; and the six mpe networks of C35's trial (tools/analysis/c35_mpe_trial.py), with
WMaxACDC. The new budget changes the constraints kept on set-covering, kbtree, qcp and drmx-atmostk; on drmx-cryptogen
and mpe only the identical clauses written once act.
Configurations of the release builds (make r) with C47's code, frozen by checksum in results/raw/c47_runs/:
  base     without switches: the code path of MaxCDCL 2026 or WMaxCDCL 2026
  default  MaxACDC's default switches (c35_enccheck.DEFAULT)
  new      the default with -acdc-budget-measure=1 -acdc-dedup
Seed 1, 300 s of CPU, 6 at a time, set-covering first; the three configurations of an instance follow each other in
the queue. Recorded per run (results/c47_runs.csv; outputs in results/raw/c47_runs/out/<config>/, not committed): the
outcome, CPU time, conflicts, decisions, propagations, instructions, peak memory, the best cost and the last lower
bound at the end, the times of better solutions (o_trace) and of the lower bound's steps (lb_trace), and the encoder's
summary. WMaxACDC writes to a pseudo-terminal (c19_dev.run_one, pty_stdout), since WMaxCDCL's code does not flush its
o lines; the search is the same. Runs already in the file are not repeated, so the same command resumes a stopped
batch.

report, per family and configuration: instances solved; the CPU time where all three solve (geometric mean of the
ratios, over the instances where one of the three needs at least 1 s); where they do not all solve, the best cost and
the lower bound at the end against the other configurations; peak memory; the constraints kept and the clauses
written; and whether the encoder's summary of each default and new run, without the counters of the search, equals
that of the debug build checked in C47's step 2 (results/raw/c47_check/<mode>/).
"""
import argparse
import csv
import json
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
LABEL = "c47_runs"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
CHECK_RAW = RES / "raw" / "c47_check"
LIMIT, SEED = 300, 1
SIMP = {"maxacdc": D.SOLVER / "maxacdc" / "code" / "simp", "wmaxacdc": D.SOLVER / "wmaxacdc" / "code" / "simp"}
CONFIGS = {
    "base": [],
    "default": E.DEFAULT,
    "new": E.DEFAULT + ["-acdc-budget-measure=1", "-acdc-dedup"],
}
CHECK_MODE = {"default": "old", "new": "new"}  # the mode of C47's check whose encoder summary a run must give
PTY = {"maxacdc": False, "wmaxacdc": True}  # MaxACDC flushes its o lines, WMaxACDC does not
ORDER = ["set-covering", "kbtree", "qcp_wt", "drmx-atmostk_wt", "drmx-cryptogen_wt", "mpe_wt"]
MPE_TRIAL = ["random-net-30-4_network-9", "random-net-180-1_network-3", "random-net-220-1_network-4",
             "random-net-100-2_network-4", "random-net-50-4_network-2", "random-net-300-1_network-8"]
FIELDS = D.FIELDS + ["solver", "file", "lb_trace", "enc", "model_error"]


def frozen():
    """The release builds, copied to RAW and named by their checksums."""
    out = {}
    RAW.mkdir(parents=True, exist_ok=True)
    for solver, simp in SIMP.items():
        src = simp / f"{solver}_release"
        dst = RAW / f"{solver}_release_{D.sha(src)}"
        if not dst.exists():
            shutil.copy2(src, dst)
        out[solver] = dst
    return out


def instances():
    """(family, file, solver) in the order of the queue."""
    out = []
    for fam in ORDER:
        fs = E.files(fam)
        if fam == "mpe_wt":
            want = {f"{n}.net.wcnf" for n in MPE_TRIAL}
            fs = [f for f in fs if E.name_of(f) in want]
            if len(fs) != len(MPE_TRIAL):
                sys.exit(f"mpe: {len(fs)} of the trial's {len(MPE_TRIAL)} networks found")
        out += [(fam, f, E.FAMILIES[fam][1]) for f in fs]
    return out


def load():
    return {(r["file"], r["config"]): r for r in csv.DictReader(open(OUT_CSV))} if OUT_CSV.exists() else {}


def jobs(done):
    return [(fam, f, solver, cfg) for fam, f, solver in instances() for cfg in CONFIGS if (f, cfg) not in done]


def settings(bins):
    return dict(binaries={s: b.name for s, b in bins.items()}, limit=LIMIT, seed=SEED, configs=CONFIGS, pty=PTY,
                files=[f for _, f, _ in instances()])


def do_list(a):
    bins = frozen()
    todo = jobs(load())
    print(f"binaries: {', '.join(b.name for b in bins.values())}; {LIMIT} s, seed {SEED}")
    for fam in ORDER:
        n = sum(1 for j in todo if j[0] == fam)
        print(f"  {fam:18s} {n // len(CONFIGS):3d} instances, {n:3d} runs to make")
    print(f"{len(todo)} runs; at most {len(todo) * LIMIT / 6 / 3600:.1f} h with 6 at a time")
    return 0


def task(bins, cm, j):
    fam, f, solver, cfg = j
    sub = RAW / "out" / cfg
    sub.mkdir(parents=True, exist_ok=True)
    base = dict(group=LABEL, family=fam, instance=E.name_of(f), config=cfg, seed=SEED, limit=LIMIT,
                binary_sha=bins[solver].name.rsplit("_", 1)[1], commit=cm, solver=solver, file=f)
    try:
        row = D.run_one(bins[solver], f, CONFIGS[cfg], SEED, LIMIT, sub, pty_stdout=PTY[solver])
    except Exception as e:  # recorded, so that one failing run does not stop the batch
        row = dict(status=f"error {type(e).__name__}: {e}"[:200])
    row.update(base)
    return row


def do_run(a):
    bins = frozen()
    D.check_label(RAW, settings(bins))
    todo = jobs(load())
    print(f"{len(todo)} runs ({', '.join(b.name for b in bins.values())}), {LIMIT} s, seed {SEED}, up to {a.jobs} "
          f"at a time ({time.strftime('%Y-%m-%d %H:%M:%S')})", flush=True)
    P.wait_for_load(a.max_load)
    cm = D.commit()
    k = [0]

    def cb(row):
        k[0] += 1
        D.append(OUT_CSV, [row], FIELDS)
        print(f"  {k[0]}/{len(todo)} {row['family']:18s} {row['instance'][:40]:40s} {row['config']:7s} "
              f"{row['status']:8s} {float(row.get('user') or 0):6.1f} s, {int(row.get('rss') or 0) / 2**20:7.0f} MiB, "
              f"best {row.get('best', '')}, lb {row.get('lb', '')} ({time.strftime('%H:%M:%S')})", flush=True)

    C46.pool(todo, lambda j: task(bins, cm, j), a.jobs, cb)
    print(f"run ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


# --- report ---------------------------------------------------------------------------------------------------------

def ok(r):
    return r is not None and r["status"] == "ok"


def cpu(r):
    return float(r["user"]) if r and r.get("user") else math.nan


def mib(r):
    return int(r["rss"]) / 2**20 if r and r.get("rss") else math.nan


def best(r):
    return int(r["best"]) if r and r.get("best") else math.inf


def lb(r):
    return int(r["lb"]) if r and r.get("lb") else -1


def enc(r):
    try:
        return json.loads(r["enc"]) if r and r.get("enc") else {}
    except ValueError:
        return {}


def gmean(xs):
    xs = [x for x in xs if x > 0 and math.isfinite(x)]
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else math.nan


def med(xs):
    xs = [x for x in xs if math.isfinite(x)]
    return st.median(xs) if xs else math.nan


def cmp3(xs):
    """lower / equal / higher counts of pairs (x, y)."""
    return f"{sum(x < y for x, y in xs)} / {sum(x == y for x, y in xs)} / {sum(x > y for x, y in xs)}"


def check_summary(fam, f, mode):
    """The encoder's summary of C47's check (debug build) without the counters of the search, or None."""
    p = CHECK_RAW / mode / fam / f"{Path(f).name}.txt"
    if not p.exists():
        return None
    for ln in reversed(p.read_text(errors="replace").splitlines()):
        if ln.startswith("c acdc-encode {"):
            j = json.loads(ln[len("c acdc-encode "):])
            return {k: v for k, v in j.items() if k not in C46.SEARCH_KEYS}
    return None


def do_report(a):
    runs = load()
    insts = instances()
    print(f"{len(runs)} of {len(insts) * len(CONFIGS)} runs done ({LIMIT} s, seed {SEED}, release builds)\n")
    fams = {fam: [(f, s) for fa, f, s in insts if fa == fam and all((f, c) in runs for c in CONFIGS)] for fam in ORDER}
    R = lambda f, c: runs.get((f, c))  # noqa: E731

    print("Solved within the limit, and CPU time where all three solve (geometric mean of the ratios, over the "
          "instances where one of the three needs at least 1 s):")
    print("| family | instances | base | default | new | new, not default | default, not new | all three (>= 1 s) | "
          "default / base | new / base | new / default |")
    print("|---|---:|---:|---:|---:|---:|---:|---|---:|---:|---:|")
    for fam, fs in fams.items():
        if not fs:
            continue
        files = [f for f, _ in fs]
        n = {c: sum(ok(R(f, c)) for f in files) for c in CONFIGS}
        nd = sum(ok(R(f, "new")) and not ok(R(f, "default")) for f in files)
        dn = sum(ok(R(f, "default")) and not ok(R(f, "new")) for f in files)
        all3 = [f for f in files if all(ok(R(f, c)) for c in CONFIGS)]
        timed = [f for f in all3 if max(cpu(R(f, c)) for c in CONFIGS) >= 1]

        def ratio(x, y):
            return gmean([max(cpu(R(f, x)), 0.01) / max(cpu(R(f, y)), 0.01) for f in timed])

        print(f"| {fam} | {len(files)} | {n['base']} | {n['default']} | {n['new']} | {nd} | {dn} | {len(all3)} "
              f"({len(timed)}) | {ratio('default', 'base'):.2f} | {ratio('new', 'base'):.2f} | "
              f"{ratio('new', 'default'):.2f} |")

    print("\nWhere the three do not all solve: best cost at the end (a solved run has the optimum; no solution counts "
          "as infinite) and last lower bound, as lower / equal / higher counts of the first against the second:")
    print("| family | instances | cost: new vs default | default vs base | new vs base | "
          "lower bound: new vs default | default vs base | new vs base |")
    print("|---|---:|---|---|---|---|---|---|")
    for fam, fs in fams.items():
        files = [f for f, _ in fs if not all(ok(R(f, c)) for c in CONFIGS)]
        if not files:
            continue
        pairs = (("new", "default"), ("default", "base"), ("new", "base"))
        costs = [cmp3([(best(R(f, x)), best(R(f, y))) for f in files]) for x, y in pairs]
        lbs = [cmp3([(lb(R(f, x)), lb(R(f, y))) for f in files]) for x, y in pairs]
        print(f"| {fam} | {len(files)} | " + " | ".join(costs) + " | " + " | ".join(lbs) + " |")

    print("\nPeak memory (MiB; median over the instances, and the median and largest ratio to base), and the "
          "encoder's time (s, median and largest):")
    print("| family | base | default | new | default / base: median, largest | new / base: median, largest | "
          "encoder default | encoder new |")
    print("|---|---:|---:|---:|---|---|---|---|")
    for fam, fs in fams.items():
        if not fs:
            continue
        files = [f for f, _ in fs]
        m = {c: [mib(R(f, c)) for f in files] for c in CONFIGS}
        rd = [mib(R(f, "default")) / mib(R(f, "base")) for f in files]
        rn = [mib(R(f, "new")) / mib(R(f, "base")) for f in files]
        et = {c: [float(enc(R(f, c)).get("time", math.nan)) for f in files] for c in ("default", "new")}
        print(f"| {fam} | {med(m['base']):.0f} | {med(m['default']):.0f} | {med(m['new']):.0f} | "
              f"{med(rd):.2f}, {max(rd):.2f} | {med(rn):.2f}, {max(rn):.2f} | "
              f"{med(et['default']):.2f}, {max(et['default']):.2f} | {med(et['new']):.2f}, {max(et['new']):.2f} |")

    print("\nThe encoding (medians), and the encoder's summary against the debug build checked in step 2 "
          "(same / compared):")
    print("| family | kept: default | kept: new | clauses: default | clauses: new | literals: default | "
          "literals: new | identical clauses skipped: new | summary same: default | new |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|---|---|")
    for fam, fs in fams.items():
        if not fs:
            continue
        files = [f for f, _ in fs]
        e = {c: [enc(R(f, c)) for f in files] for c in ("default", "new")}

        def mk(c, *keys):
            return med([sum(float(j.get(k, 0)) for k in keys) if j else math.nan for j in e[c]])

        same = {}
        for c in ("default", "new"):
            got = [(check_summary(fam, f, CHECK_MODE[c]), enc(R(f, c))) for f in files]
            got = [(x, {k: v for k, v in y.items() if k not in C46.SEARCH_KEYS}) for x, y in got if x is not None and y]
            same[c] = f"{sum(x == y for x, y in got)} / {len(got)}"
        print(f"| {fam} | {mk('default', 'budget_kept', 'ns_kept'):.0f} | {mk('new', 'budget_kept', 'ns_kept'):.0f} | "
              f"{mk('default', 'clauses'):.0f} | {mk('new', 'clauses'):.0f} | {mk('default', 'literals'):.0f} | "
              f"{mk('new', 'literals'):.0f} | {mk('new', 'dup_skipped'):.0f} | {same['default']} | {same['new']} |")

    print("\nInstances that one configuration solves and another does not (CPU s, or the best cost and lower bound "
          "at the end):")
    for fam, fs in fams.items():
        for f, _ in fs:
            rs = {c: R(f, c) for c in CONFIGS}
            if len({ok(r) for r in rs.values()}) > 1:
                cells = [f"{c} {cpu(r):.1f} s" if ok(r) else f"{c} {r['status']} (best {r['best'] or '-'}, "
                         f"lb {r['lb'] or '-'})" for c, r in rs.items()]
                print(f"  {fam:18s} {E.name_of(f)[:44]:44s} " + "; ".join(cells))
    bad = [r for r in runs.values() if r["status"] not in ("ok", "timeout")]
    if bad:
        print("\nRuns with another outcome:")
        for r in bad:
            print(f"  {r['family']} {r['instance']} {r['config']}: {r['status']} (exit {r['exit_code']}) "
                  f"{r.get('model_error', '')}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("list")
    r = sub.add_parser("run")
    r.add_argument("--jobs", type=int, default=6)
    r.add_argument("--max-load", type=float, default=4.0)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"list": do_list, "run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
