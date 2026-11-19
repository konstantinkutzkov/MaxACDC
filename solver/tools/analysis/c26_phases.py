#!/usr/bin/env python3
"""C26, step 3 (19 Nov): the two phases on C24's five instances (solver/PLAN.md, C24 step 3, C26 steps 2 and 3).

    python3 -I tools/analysis/c26_phases.py list
    python3 -I tools/analysis/c26_phases.py run [--jobs 6] [--first N] [--max-load 4]
    python3 -I tools/analysis/c26_phases.py report

Five configurations on each instance and seed (seeds 1 to 4), an hour of CPU in all, both phases counted
(PLAN.md, "The variants of MaxACDC"; the user, 19 Nov: "Let us remove variants 2 and 3, and test MaxACDC with
budgets 2 and 4 (so, we will have budgets 1, 2 and 4 + two phases with MaxCDCL for two minutes)"):
  maxcdcl      MaxCDCL's default version (the fork without switches), the benchmark
  maxacdc      MaxACDC with the current settings, budget 1 (variant 0)
  maxacdc_b2   the same with budget 2 (variant 4a)
  maxacdc_b4   the same with budget 4 (variant 4b)
  p1_maxacdc   phase 1, then MaxACDC (budget 1) with -init-ub=<phase 1's cost> (variant 1)
Where budget 4 keeps the same constraints as budget 2 (by c25_usefulness's mirror of the encoder; on the reg4 graphs
both keep every constraint), its run would repeat budget 2's conflict for conflict: it is not run, and the report
counts budget 2's run for it.
No variant of MaxCDCL is run (19 Nov, the user: "we should not evaluate different variants of MaxCDCL. We are only
interested in the default version of MaxCDCL as a benchmark and then we try to come up with a default version of
MaxACDC"); until then a fourth configuration, phase 1 then MaxCDCL, was planned as a control.
Phase 1 is MaxCDCL alone for 120 s of CPU with the pair's seed. Its search repeats conflict for conflict, so the cost
it holds at 120 s is read from the pair's maxcdcl run (o_trace; its clock is the wall clock, at least the CPU time, so
the cost read is never better than phase 1's own). Phase 2 runs for at most 3,480 s, and a pair's time is 120 s plus
phase 2's CPU time. With -init-ub the solver first prints the given cost as an o line, then looks for a cheaper
solution, and exits with code 20 when there is none (status ok, see c19_dev.run_one). Where MaxCDCL alone finishes
within 120 s, phase 1 is the whole run and there is no phase 2.

The runs already on disk (binary 5b04745e47b7, ON_DISK) are used, not repeated; a run with -init-ub on disk counts
only if its given cost is phase 1's cost of its pair. A phase-2 run waits for its pair's maxcdcl run. New rows go to
results/c26_phases.csv, the complete outputs to results/raw/c26_phases/out/<configuration>/ (not committed), the
binary is frozen there and must be the one of the runs on disk; a solved maxcdcl run also goes to the store
(results/maxcdcl_baseline.csv, source c26_phases). At most --jobs runs at a time; each free slot takes the first run in
the order of jobs(), so the long runs start first. --first N runs only the next N runs that can start.

report: per pair the time of each configuration, and when MaxCDCL and MaxACDC alone first hold the cost both of them
reach (whether the constraints keep MaxACDC from strong solutions, and so from strong upper bounds, early); then each
comparison by C24's win rule: more pairs solved, or as many and the geometric mean of the time ratios over the pairs
both solve below 1 by two standard errors (the instances fixed, the seeds random: c19_progress.spread).
"""
import argparse
import json
import math
import re
import shutil
import sys
import time
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c20_frontier as F  # noqa: E402

RES = D.RES
LABEL = "c26_phases"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
FIELDS = D.FIELDS + ["init_ub"]
# C24 step 3 (19 Nov): the five instances for design, by MaxCDCL's time on seed 1, the longest first: reg4-190_s2,
# which neither solver solves in an hour (the user: "yes, go 5 instances and 4 seeds"), then the four of the window
INSTANCES = (
    "data/converted/data/generated/c19/gen-maxcut-reg4-190/gen-maxcut-reg4-190_s2.mc.wcnf",
    "data/converted/data/generated/c19/gen-maxcut-reg4-190/gen-maxcut-reg4-190_s3.mc.wcnf",
    "data/converted/data/generated/c19/gen-maxcut-reg4-160/gen-maxcut-reg4-160_s3.mc.wcnf",
    "data/generated/c19/gen-random_support-90/gen-random_support-90_s2.wcnf",
    "data/generated/c19/gen-gnp-d16-120/gen-gnp-d16-120_s1.wcnf",
)
SEEDS = (1, 2, 3, 4)
LIMIT, PHASE1 = 3600, 120
BINARY_SHA = "5b04745e47b7"


def budget(k):
    """The current settings with budget k in place of 1."""
    assert "-acdc-budget=1" in F.RULE
    return [f"-acdc-budget={k}" if f == "-acdc-budget=1" else f for f in F.RULE]


CONFIGS = {"maxcdcl": [], "maxacdc": F.RULE, "maxacdc_b2": budget(2), "maxacdc_b4": budget(4),
           "p1_maxacdc": F.RULE}  # p1_maxacdc: plus -init-ub
NAMES = {"maxcdcl": "MaxCDCL", "maxacdc": "MaxACDC, budget 1", "maxacdc_b2": "MaxACDC, budget 2",
         "maxacdc_b4": "MaxACDC, budget 4", "p1_maxacdc": "phase 1 + MaxACDC"}
# the runs on disk: (file, its configuration, ours, the raw folder whose manifest holds the switches of a p1 run)
ON_DISK = (("c20_frontier.csv", "maxcdcl", "maxcdcl", None), ("c20_frontier.csv", "rule", "maxacdc", None),
           ("c24_maxcdcl.csv", "plain", "maxcdcl", None),
           ("c20_single_reg4-190-s3-seeds.csv", "maxcdcl", "maxcdcl", None),
           ("c20_single_reg4-190-s3-seeds.csv", "rule", "maxacdc", None),
           ("c20_single_reg4-190-s3-ub.csv", "rule_ub", "p1_maxacdc", "c20_single_reg4-190-s3-ub"))
# what a p1 run on disk must have been: our switches and -init-ub
BASE = {"p1_maxacdc": F.RULE}


def same_b4_b2(instances=INSTANCES):
    """{instance: whether budgets 4 and 2 keep the same constraints}, by c25_usefulness's mirror of the encoder (no
    hard clauses on these instances: by size, then variable, first fit within k times the soft clauses)."""
    import c20_trail as T
    import c25_usefulness as U
    out = {}
    for p in instances:
        inst = D.REPO / p
        _, cons = T.constraints(inst)
        nsoft = len([1 for x in open(inst) if x.strip() and not x.startswith(("c", "p", "h"))])
        sizes = [U.form_size(c) for c in cons]
        out[p] = U.kept(cons, sizes, 2 * nsoft)[0] == U.kept(cons, sizes, 4 * nsoft)[0]
    return out


def family(path):
    """gen-maxcut-reg4-190 -> gen-maxcut-reg4."""
    return re.sub(r"-\d+$", "", Path(path).parent.name)


def given(flags):
    """The cost given by -init-ub=<cost> among the switches, or None."""
    for f in flags:
        if f.startswith("-init-ub="):
            return int(f.split("=", 1)[1])
    return None


def trace(row):
    return [(float(t), int(c)) for t, c in (x.split(":") for x in row.get("o_trace", "").split())]


def phase1(row, at=PHASE1):
    """(the cost the maxcdcl run holds at `at` s by its o_trace, or None without a solution by then; whether the next
    better solution comes so soon after `at` that the CPU clock could put it before `at`: the trace's clock is the
    wall clock, and the run's CPU time is user / real of it)."""
    tr = trace(row)
    before = [c for t, c in tr if t <= at]
    after = [t for t, c in tr if t > at]
    real = float(row.get("real") or 0)
    ratio = float(row["user"]) / real if real else 1.0
    return (before[-1] if before else None), bool(after) and after[0] * ratio <= at


def within_phase1(m):
    """MaxCDCL alone finished within phase 1: the two-phase run is that run, with no phase 2."""
    return m is not None and m["status"] == "ok" and float(m["user"]) <= PHASE1


def manifest_flags(folder, theirs):
    m = RES / "raw" / folder / "manifest.json"
    return json.loads(m.read_text())["configs"][theirs] if m.exists() else None


def load(instances=INSTANCES, seeds=SEEDS):
    """{(configuration, instance, seed): row}: the runs on disk, then this step's own rows."""
    runs, skipped = {}, []
    for f, theirs, ours, folder in ON_DISK:
        flags = manifest_flags(folder, theirs) if folder else None
        for r in D.read(RES / f):
            if r["config"] != theirs or r["instance"] not in instances or int(r["seed"]) not in seeds:
                continue
            if r["binary_sha"] != BINARY_SHA:
                skipped.append((f, theirs, r["instance"], r["seed"], f"binary {r['binary_sha']}"))
                continue
            if ours.startswith("p1_"):
                if flags is None or [x for x in flags if not x.startswith("-init-ub")] != BASE[ours]:
                    skipped.append((f, theirs, r["instance"], r["seed"], f"switches {flags}"))
                    continue
                r = dict(r, init_ub=str(given(flags)))
            runs[(ours, r["instance"], int(r["seed"]))] = r
    for r in D.read(OUT_CSV):
        runs[(r["config"], r["instance"], int(r["seed"]))] = r
    # a p1 run counts only with phase 1's cost of its pair
    for (cfg, p, s), r in list(runs.items()):
        if cfg.startswith("p1_"):
            m = runs.get(("maxcdcl", p, s))
            c = phase1(m)[0] if m is not None else None
            if m is None or ("" if c is None else str(c)) != str(r.get("init_ub", "")):
                skipped.append(("", cfg, p, s, f"given {r.get('init_ub')}, phase 1 {c}"))
                del runs[(cfg, p, s)]
    return runs, skipped


def jobs(runs, instances=INSTANCES, seeds=SEEDS, same=None):
    """([(configuration, instance, seed, switches, limit)] of the missing runs that can start now, MaxCDCL alone
    first (phase 2 waits for it), then by instance as listed (the longest first), phase 2 first, then budgets 2, 4
    and 1; the number of phase-2 runs that wait for their pair's maxcdcl run). `same`: {instance: budget 4 keeps
    budget 2's constraints}, where budget 4 is not run."""
    same = same or {}
    first, rest, waiting = [], [], 0
    for p in instances:
        for cfg in ("p1_maxacdc", "maxacdc_b2", "maxacdc_b4", "maxacdc"):
            if cfg == "maxacdc_b4" and same.get(p):
                continue
            for s in seeds:
                if (cfg, p, s) in runs:
                    continue
                if not cfg.startswith("p1_"):
                    rest.append((cfg, p, s, list(CONFIGS[cfg]), LIMIT))
                    continue
                m = runs.get(("maxcdcl", p, s))
                if m is None:
                    waiting += 1
                    continue
                if within_phase1(m):
                    continue
                c, _ = phase1(m)
                rest.append((cfg, p, s, list(CONFIGS[cfg]) + ([f"-init-ub={c}"] if c is not None else []),
                             LIMIT - PHASE1))
        first += [("maxcdcl", p, s, [], LIMIT) for s in seeds if ("maxcdcl", p, s) not in runs]
    return first + rest, waiting


def pair_time(cfg, p, s, runs, same=None):
    """(solved, CPU seconds with both phases) of a configuration on a pair; None if it has not run. Budget 4 where it
    keeps budget 2's constraints (`same`) is budget 2's run."""
    if cfg == "maxacdc_b4" and (same or {}).get(p):
        cfg = "maxacdc_b2"
    m = runs.get(("maxcdcl", p, s))
    if cfg.startswith("p1_") and within_phase1(m):
        return True, float(m["user"])
    r = runs.get((cfg, p, s))
    if r is None:
        return None
    u = float(r["user"] or 0)
    if cfg.startswith("p1_"):
        return r["status"] == "ok" and u <= LIMIT - PHASE1, PHASE1 + min(u, LIMIT - PHASE1)
    return r["status"] == "ok", u


def compare(a, b, runs, instances=INSTANCES, seeds=SEEDS, same=None):
    """C24's win rule for configuration a against b: (pairs a solves, pairs b solves, pairs both have run, the
    ratios a / b per instance over the pairs both solve, the verdict)."""
    na = nb = n = 0
    groups = []
    for p in instances:
        g = []
        for s in seeds:
            x, y = pair_time(a, p, s, runs, same), pair_time(b, p, s, runs, same)
            if x is None or y is None:
                continue
            n += 1
            na += x[0]
            nb += y[0]
            if x[0] and y[0]:
                g.append(x[1] / y[1])
        groups.append(g)
    m, se = P.spread(groups)
    if na != nb:
        verdict = f"{NAMES[a] if na > nb else NAMES[b]} solves more"
    elif math.isnan(m) or math.isnan(se):
        verdict = "too few pairs to tell"
    elif m * math.exp(2 * se) < 1:
        verdict = f"as many solved, {NAMES[a]} faster"
    elif m * math.exp(-2 * se) > 1:
        verdict = f"as many solved, {NAMES[b]} faster"
    else:
        verdict = "as many solved, no difference shown"
    return na, nb, n, groups, verdict


def short(p):
    return Path(p).name.replace("gen-maxcut-", "").replace("gen-", "").replace(".mc.wcnf", "").replace(".wcnf", "")


def do_list(a):
    runs, skipped = load()
    same = same_b4_b2()
    todo, waiting = jobs(runs, same=same)
    print("budget 4 keeps budget 2's constraints (not run; budget 2's run counts) on: "
          + (", ".join(short(p) for p in INSTANCES if same[p]) or "none") + "\n")
    print(f"phase 1: MaxCDCL's cost at {PHASE1} s, from its run of each pair\n")
    print("| instance | seed | phase 1's cost | MaxCDCL's final cost | next better solution at |")
    print("|---|---:|---:|---:|---:|")
    for p in INSTANCES:
        for s in SEEDS:
            m = runs.get(("maxcdcl", p, s))
            if m is None:
                print(f"| {short(p)} | {s} | after its maxcdcl run | | |")
                continue
            c, unsure = phase1(m)
            nxt = [t for t, _ in trace(m) if t > PHASE1]
            print(f"| {short(p)} | {s} | {c}{' (unsure)' if unsure else ''} | {m['best']} | "
                  f"{f'{nxt[0]:.0f} s' if nxt else '-'} |")
    print(f"\n{len(todo)} runs can start, {waiting} wait for their pair's maxcdcl run; "
          f"{len(todo) + waiting} in all:")
    for cfg, p, s, flags, limit in todo:
        ub = given(flags)
        print(f"  {cfg:10s} {short(p):24s} s{s} limit {limit}{f', -init-ub={ub}' if ub is not None else ''}")
    for k in skipped:
        print("  not used:", k)
    return 0


def do_run(a):
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    frozen = RAW / "maxacdc"
    bsha = D.sha(a.binary)
    if bsha != BINARY_SHA:
        sys.exit(f"{a.binary} is {bsha}; the runs on disk are {BINARY_SHA}")
    if frozen.exists() and D.sha(frozen) != bsha:
        sys.exit(f"{frozen} holds another binary; a label belongs to one binary")
    if not frozen.exists():
        shutil.copy2(a.binary, frozen)
    D.check_label(RAW, dict(binary=bsha, limit=LIMIT, phase1=PHASE1, configs=CONFIGS, instances=INSTANCES,
                            seeds=SEEDS))
    runs, _ = load()
    same = same_b4_b2()
    todo, waiting = jobs(runs, same=same)
    total = len(todo) + waiting if not a.first else min(a.first, len(todo) + waiting)
    print(f"{total} runs ({bsha}), up to {a.jobs} at a time", flush=True)
    P.wait_for_load(a.max_load)
    cm, t0 = D.commit(), time.time()
    started, left = set(), a.first

    def task(j):
        cfg, p, s, flags, limit = j
        sub = RAW / "out" / cfg
        sub.mkdir(parents=True, exist_ok=True)
        row = D.run_one(frozen, p, flags, s, limit, sub)
        row.update(group=LABEL, family=family(p), instance=p, config=cfg, seed=s, limit=limit, binary_sha=bsha,
                   commit=cm, init_ub="" if given(flags) is None else given(flags))
        return row

    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        running = {}

        def fill():
            """Start runs while a slot is free, each time the first in the order of jobs(): a phase-2 run that a
            finished maxcdcl run has just made possible goes before the shorter runs of later instances."""
            nonlocal left
            for j in jobs(runs, same=same)[0]:
                if len(running) >= a.jobs or (left is not None and left <= 0):
                    break
                if j[:3] in started:
                    continue
                started.add(j[:3])
                running[ex.submit(task, j)] = j[:3]
                if left is not None:
                    left -= 1

        fill()
        k = 0
        while running:
            done, _ = wait(running, return_when=FIRST_COMPLETED)
            for f in done:
                running.pop(f)
                row = f.result()
                k += 1
                D.append(OUT_CSV, [row], FIELDS)
                runs[(row["config"], row["instance"], int(row["seed"]))] = row
                if row["config"] == "maxcdcl" and row["status"] == "ok" and \
                        (row["instance"], row["seed"]) not in D.stored_by_path():
                    srow = {x: row.get(x, "") for x in D.mb.FIELDS}
                    srow.update(path=row["instance"], optimum=row["best"], source=LABEL)
                    D.mb.append([srow])
                print(f"  {k}/{total} {row['config']:10s} {short(row['instance']):24s} s{row['seed']} "
                      f"{row['status']:8s} {float(row['user'] or 0):7.1f} s, best {row['best'] or '-'}"
                      f"{', given ' + str(row['init_ub']) if row['init_ub'] != '' else ''}, "
                      f"{time.time() - t0:.0f} s in all", flush=True)
            fill()
    return 0


def cell(cfg, p, s, runs, same=None):
    t = pair_time(cfg, p, s, runs, same)
    if t is None:
        return "not run"
    solved, u = t
    as_b2 = cfg == "maxacdc_b4" and (same or {}).get(p)
    r = runs.get(("maxacdc_b2" if as_b2 else cfg, p, s))
    extra = " (= budget 2)" if as_b2 else ""
    if cfg.startswith("p1_") and r is not None:
        ub = int(r["init_ub"]) if r.get("init_ub") not in ("", None) else None
        better = [(tt, c) for tt, c in trace(r) if ub is not None and c < ub]
        if better:
            extra = f" ({better[-1][1]} at {PHASE1 + better[-1][0]:.0f} s)"
    return (f"{u:,.0f} s" if solved else f"not solved, best {r['best'] if r else '-'}") + extra


def reach(row, cost):
    """The first time (s, by the trace's clock) at which the run holds a cost of at most `cost`, or None."""
    return next((t for t, c in trace(row) if c <= cost), None)


def early(p, s, runs, cfg="maxacdc"):
    """(the cost both MaxCDCL and the MaxACDC configuration reach, the time each first holds it) on a pair; None
    without both runs or without a solution from each."""
    m, x = runs.get(("maxcdcl", p, s)), runs.get((cfg, p, s))
    if m is None or x is None or not m.get("best") or not x.get("best"):
        return None
    k = max(int(m["best"]), int(x["best"]))
    return k, reach(m, k), reach(x, k)


def early_groups(runs, instances=INSTANCES, seeds=SEEDS, cfg="maxacdc"):
    """Per instance, the MaxACDC configuration's time over MaxCDCL's to first hold the cost both reach (times of at
    least 1 s); the pairs where MaxACDC is later, and the pairs counted."""
    groups, later, n = [], 0, 0
    for p in instances:
        g = []
        for s in seeds:
            e = early(p, s, runs, cfg)
            if e is None or e[1] is None or e[2] is None:
                continue
            n += 1
            later += e[2] > e[1]
            g.append(max(e[2], 1.0) / max(e[1], 1.0))
        groups.append(g)
    return groups, later, n


def do_report(a):
    runs, skipped = load()
    same = same_b4_b2()
    cfgs = list(CONFIGS)
    print("| instance | seed | phase 1's cost | " + " | ".join(NAMES[c] for c in cfgs) +
          " | cost both reach: MaxCDCL, MaxACDC at |")
    print("|---|---:|---:|" + "---:|" * len(cfgs) + "---:|")
    for p in INSTANCES:
        for s in SEEDS:
            m = runs.get(("maxcdcl", p, s))
            c = phase1(m)[0] if m is not None else "-"
            e = early(p, s, runs)
            et = "-" if e is None else (f"{e[0]}: {e[1]:,.0f} s, {e[2]:,.0f} s" if None not in e else f"{e[0]}: -")
            print(f"| {short(p)} | {s} | {c} | " + " | ".join(cell(x, p, s, runs, same) for x in cfgs) + f" | {et} |")
    print("\nThe time to first hold the cost both reach, against MaxCDCL (two standard errors):")
    for cfg in ("maxacdc", "maxacdc_b2", "maxacdc_b4"):
        rs = runs
        if cfg == "maxacdc_b4":  # where budget 4 keeps budget 2's constraints, budget 2's runs
            rs = dict(runs)
            rs.update({("maxacdc_b4", q, t): r for (c, q, t), r in runs.items() if c == "maxacdc_b2" and same[q]})
        groups, later, n = early_groups(rs, cfg=cfg)
        print(f"  {NAMES[cfg]}: {P.show_spread(groups)}; later on {later} of {n} pairs")
    print("\n| configuration | against | solved | ratio of times where both solve (two standard errors) | verdict |")
    print("|---|---|---:|---:|---|")
    for x, y in (("maxacdc", "maxcdcl"), ("maxacdc_b2", "maxcdcl"), ("maxacdc_b4", "maxcdcl"), ("p1_maxacdc", "maxcdcl"),
                 ("maxacdc_b2", "maxacdc"), ("maxacdc_b4", "maxacdc"), ("p1_maxacdc", "maxacdc")):
        na, nb, n, groups, verdict = compare(x, y, runs, same=same)
        print(f"| {NAMES[x]} | {NAMES[y]} | {na} against {nb} of {n} | {P.show_spread(groups)} | {verdict} |")
    for k in skipped:
        print("not used:", k)
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("list")
    p = sub.add_parser("run")
    p.add_argument("--binary", default=str(D.g.DEFAULT_BINARY))
    p.add_argument("--first", type=int, help="only the next N runs that can start")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:] if len(argv) > 1 else ["list"])
    return {"list": do_list, "run": do_run, "report": do_report}[a.cmd or "list"](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
