#!/usr/bin/env python3
"""C39 part 2 (26 Nov): MaxACDC's observe runs, which record the features for the decision model
(notes/c39_drop_design.md, "features first, the model later").

    python3 -I tools/analysis/c39_observe_runs.py run --set first18 [--jobs 6]
    python3 -I tools/analysis/c39_observe_runs.py run --set maxcut12_seeds [--jobs 6]
    python3 -I tools/analysis/c39_observe_runs.py run --set census22 --detach
    python3 -I tools/analysis/c39_observe_runs.py report [--set first18 | census22]

The user, 26 Nov: "Let us rather collect features from such runs on which we can later fit a model", "And we will
slowly collect data also from other instances", then "Yes, run the 18 observe runs". Each run: the release build
(maxacdc/code/simp/maxacdc_release) with the default switches and -acdc-drop-observe, the default seed, at most
300 s of CPU, six at a time. Its output keeps the start, check and end lines with the running totals
(maxacdc/FORK.md). The search is MaxACDC's (checked by c39_observe_check.py), so each run's conflicts must equal the
stored MaxACDC run's of the same seed, and its outcome against MaxCDCL comes from the stored runs.

Sets:
  - first18: instances with outcomes in stored runs whose MaxACDC run outlasts the first check (about a minute):
      - the 12 Max-Cut instances of the trial's first sample that MaxACDC needed 80 to 300 s for (spin glasses 5_3,
        5_6 and 5_7, and nine pm1s_100 graphs; results/c49_trialtest.csv, one seed);
      - six with hard clauses (results/c49_trialtest2.csv): tpr, haplotype-assembly, lights-out and unknown, with
        outcomes on three seeds (results/c49_seedcheck.csv); decision-trees, whose search the seed cannot change;
        generalized-hypertree-width, the encoder's fault.
    Left out of the design's 31: the six that the checks already recorded (results/raw/c39_observe/out/), the six
    that end before the first check (spin glasses 5_2, 5_4, 5_5, 5_8 and 5_10, pm1s_100.9: at most 46 s), and
    overcommitted-scheduling (in the checks; it ends before its first check).
  - maxcut12_seeds (26 Nov; the user: "Yes, do steps 1 and 2"): the 12 Max-Cut instances of first18 on seeds 1 and 2
    (-rnd-seed), each with MaxCDCL (`base`: the same release build without switches, whose search is the frozen
    build's) and MaxACDC in the observe mode (`observe`): their labels had one seed, which within a family is mostly
    noise (results/c49_seedcheck.csv). The observe mode adds about 2 to 3% to MaxACDC's time on these (the default
    seed's runs against the stored ones), and the outcome uses that time.
  - census22 (26 Nov; the user: "And why not run both at once, collect data points when possible"): the unweighted
    census instances with constraints in a counting form (results/c49_sample_enc.csv) that can still give a data
    point, each with MaxCDCL (`base`) and MaxACDC's observe mode (`observe`) at the default seed, at most 600 s each, so
    that no separate screen is needed: an instance gives a data point when MaxACDC reaches its first check and at least
    one of the two solves it. Left out by stored runs: the six that MaxACDC solved within a minute in the census's
    encoder checks (no check before the end), set-covering (C47: out of reach; 7779f36464 timed out at 300 s with both
    solvers, results/c49_trialtest2.csv) and circuit-debugging a2bc02ec50 (labelled on three seeds,
    results/c49_seedcheck.csv). The large ones (at least 1 GiB after 3 s, or a text of at least 40 MiB; up to 6 GiB in
    MaxACDC's 120 s run of SeanSafarpour 698a47fe76) run at most two at a time. With --detach the batch runs in its own
    session with caffeinate tied to it (at most 44 x 600 s of CPU, about 80 minutes six at a time).
  - single42 (26 Nov): the same pairs on one instance from each unweighted census family whose constraints are all
    written as single clauses and that had no observe run yet (OBSERVED_SINGLE): of the instances with such
    constraints and clauses written for them, not solved by MaxACDC within a minute in the census's encoder checks, the
    middle one by variables (the lower middle for an even count). 42 families; 11 more have only instances solved
    within a minute. At most 84 x 600 s of CPU. --after <pid> starts it when that batch has ended.
  - siblings28 (26 Nov): the same pairs on one more instance in each single42 family without a data point, from
    the census sample (the same filter as single42): the smallest smaller one where single42's instance reached
    checks but neither solver solved it in 600 s, the largest larger one where it ended before MaxACDC's first check.
    28 families; 9 have no instance in that direction.
  - near4 (26 Nov; the user: "yes"): the same pairs with at most 3600 s on the four instances that both solvers left
    unsolved in 600 s although nearly solved (best cost against best lower bound): railway-timetabling 085bf43f01
    (6,150 against 6,129), bcp c93d228053 (943 / 932), single-machine-scheduling a0f00d71a8 (75 / 74),
    inconsistency-measurement eb4d2a530c (34 / 32). The same seed repeats the same search, so these runs extend the
    600 s ones; their outputs are tagged .h1, and c39_features.py takes them in place of the shorter ones.
  - census22_seeds, single42_seeds, siblings28_seeds (26 Nov; the user: "Yes, start both", then "yes"): the instances of census22 (single42) that
    gave a data point at the default seed, on seeds 1 and 2 with both solvers, so that their labels rest on three
    seeds (one seed is mostly noise, results/c49_seedcheck.csv). census22 gave three: program-disambiguation
    ae0dee32c8, max-cut d4256b3e26 and 1aa2db9488.
Rows in results/c39_observe_runs.csv; outputs in results/raw/c39_observe_runs/out/ (not committed).
"""
import argparse
import csv
import json
import math
import os
import re
import subprocess
import sys
import threading
import time
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c35_enccheck as E  # noqa: E402
import c35_trial as TR  # noqa: E402
import c49_runs as R  # noqa: E402

RES = D.RES
OUT = RES / "c39_observe_runs.csv"
RAW = RES / "raw" / "c39_observe_runs"
BIN = D.SOLVER / "maxacdc" / "code" / "simp" / "maxacdc_release"
LIMITS = {"first18": 300, "maxcut12_seeds": 300, "census22": 600, "single42": 600, "siblings28": 600, "near4": 3600}
PAIR_SETS = ("census22", "single42", "siblings28", "near4")  # MaxCDCL and MaxACDC's observe run, the default seed
TAGS = {"near4": ".h1", "near4_seeds": ".h1"}  # a longer run: <stem>.<config>[.s<seed>].h1.txt
SEED_SETS = {f"{s}_seeds": s for s in PAIR_SETS}  # their data points on seeds 1 and 2, with the set's limit
LIMITS.update({f"{s}_seeds": LIMITS[s] for s in PAIR_SETS})
NEAR4 = ("085bf43f01", "c93d228053", "a0f00d71a8", "eb4d2a530c")  # nearly solved at 600 s (results.md, 26 Nov)
OBSERVED_SINGLE = ["decision-trees", "generalized-hypertree-width", "haplotype-assembly",  # 26 Nov: observe runs exist
                   "iam-privilege-escalation-repair", "lights-out", "max-clique", "maximum-common-subgraph",
                   "overcommitted-scheduling", "tpr", "unknown"]
FIRST_CHECK_S = 60  # MaxACDC's first check comes after about a minute (notes/c39_drop_design.md, section 3)
BIG_AT_ONCE = 2
FLAGS = list(E.DEFAULT) + ["-acdc-drop-observe"]
FIELDS = ["set", "group", "family", "name", "file", "config", "seed", "binary_sha", "limit", "status", "exit_code",
          "user", "real", "rss", "conflicts", "checks", "drop_end", "started", "ended"]
MAXCUT12 = ["spinglass5_3.pm3.wcnf", "spinglass5_6.pm3.wcnf", "spinglass5_7.pm3.wcnf"] + [
    f"pm1s_100.{k}.wcnf" for k in range(9)]
HARD6 = ["tpr", "haplotype-assembly", "lights-out", "unknown", "decision-trees", "generalized-hypertree-width"]


def stored():
    """(file, seed) -> {config: row} from the stored pair runs: default seed 'd', seeds '1' and '2'."""
    by = defaultdict(dict)
    for f in ("c49_trialtest.csv", "c49_trialtest2.csv"):
        for r in csv.DictReader(open(RES / f)):
            if r["config"] in ("base", "acdc"):
                by[(r["file"], "d")][r["config"]] = r
    if (RES / "c49_seedcheck.csv").exists():
        for r in csv.DictReader(open(RES / "c49_seedcheck.csv")):
            by[(r["file"], r["seed"])][r["config"]] = r
    if OUT.exists():  # this script's pairs, MaxCDCL and MaxACDC's observe run: maxcut12_seeds' seeds 1 and 2, census22
        for r in csv.DictReader(open(OUT)):
            if r.get("seed") in ("1", "2") or r["set"] in PAIR_SETS:
                by[(r["file"], r.get("seed") or "d")]["base" if r["config"] == "base" else "acdc"] = r
    return by


def jobs_of(name):
    """(instance, config, seed) of a set; seed 'd' is the default seed."""
    if name == "first18":
        return [(i, "observe", "d") for i in instances("first18")]
    if name == "maxcut12_seeds":
        return [(i, cfg, sd) for i in instances("first18") if i["group"] == "maxcut" for sd in ("1", "2")
                for cfg in ("base", "observe")]
    if name in PAIR_SETS:
        return [(i, cfg, "d") for i in instances(name) for cfg in ("base", "observe")]
    if name in SEED_SETS:
        return [(i, cfg, sd) for i in points_of(SEED_SETS[name]) for sd in ("1", "2") for cfg in ("base", "observe")]
    sys.exit(f"no set {name}")


def points_of(name):
    """The instances of a pair set that gave a data point at the default seed: MaxACDC reached its first check and at
    least one of the two solvers solved the instance."""
    by = defaultdict(dict)
    for r in load():
        if r["set"] == name:
            by[r["file"]][r["config"]] = r
    out = []
    for i in instances(name):
        b, c = by[i["file"]].get("base"), by[i["file"]].get("observe")
        if b and c and int(c["checks"] or 0) > 0 and "ok" in (b["status"], c["status"]):
            out.append(i)
    return out


def is_big(r):
    return int(r["rss"] or 0) >= 2**30 or int(r["text_bytes"] or 0) >= 40 * 2**20


def single42():
    """The set single42 (the module's docstring), from the census's encoder checks."""
    fam = defaultdict(list)
    for r in csv.DictReader(open(RES / "c49_sample_enc.csv")):
        if r["group"] == "census" and r["kind"] == "unweighted":
            fam[r["family"]].append(r)
    out = []
    for f, rs in sorted(fam.items()):
        if (f in OBSERVED_SINGLE or any(int(r["counting"] or 0) > 0 for r in rs)
                or not any(int(r["one_clause"] or 0) > 0 for r in rs)):
            continue
        elig = sorted([r for r in rs if int(r["one_clause"] or 0) > 0 and int(r["clauses"] or 0) > 0
                       and not (r["status"] == "ok" and float(r["user"] or 0) < FIRST_CHECK_S)],
                      key=lambda r: (int(r["vars"] or 0), r["hash"]))
        if elig:
            r = elig[(len(elig) - 1) // 2]
            out.append(dict(group="census", family=f, name=r["hash"], file=r["file"], big=is_big(r)))
    assert len(out) == 42, len(out)
    return out


def census22():
    """The set census22 (the module's docstring), from the census's encoder checks."""
    labelled = {r["file"] for r in csv.DictReader(open(RES / "c49_seedcheck.csv"))}
    out = []
    for r in csv.DictReader(open(RES / "c49_sample_enc.csv")):
        if r["group"] != "census" or r["kind"] != "unweighted" or int(r["counting"] or 0) == 0:
            continue
        if r["family"] == "set-covering" or r["file"] in labelled:
            continue
        if r["status"] == "ok" and float(r["user"] or 0) < FIRST_CHECK_S:
            continue
        out.append(dict(group="census", family=r["family"], name=r["hash"], file=r["file"], big=is_big(r)))
    assert len(out) == 22, len(out)
    return out


def siblings28():
    """The set siblings28 (the module's docstring), from single42's runs and the census's encoder checks."""
    by = defaultdict(dict)
    for r in load():
        if r["set"] == "single42":
            by[r["file"]][r["config"]] = r
    ran = {r["file"] for r in load() if r["set"] == "single42"}  # fixed, so later sets cannot change the choice
    fam = defaultdict(list)
    for r in csv.DictReader(open(RES / "c49_sample_enc.csv")):
        if r["group"] == "census" and r["kind"] == "unweighted":
            fam[r["family"]].append(r)
    out = []
    for i in single42():
        b, c = by[i["file"]].get("base"), by[i["file"]].get("observe")
        checked, solved = int(c["checks"] or 0) > 0, "ok" in (b["status"], c["status"])
        if checked and solved:
            continue  # a data point already
        size = next(int(r["vars"] or 0) for r in fam[i["family"]] if r["file"] == i["file"])
        elig = sorted([r for r in fam[i["family"]] if int(r["one_clause"] or 0) > 0 and int(r["clauses"] or 0) > 0
                       and not (r["status"] == "ok" and float(r["user"] or 0) < FIRST_CHECK_S) and r["file"] not in ran],
                      key=lambda r: (int(r["vars"] or 0), r["hash"]))
        # reached checks but neither solved it: the smallest smaller one; ended before the first check: the largest
        cand = [r for r in elig if (int(r["vars"] or 0) < size if checked else int(r["vars"] or 0) > size)]
        if cand:
            r = cand[0] if checked else cand[-1]
            out.append(dict(group="census", family=i["family"], name=r["hash"], file=r["file"], big=is_big(r)))
    assert len(out) == 28, len(out)
    return out


def instances(name):
    if name == "census22":
        return census22()
    if name == "single42":
        return single42()
    if name == "siblings28":
        return siblings28()
    if name == "near4":
        out = [dict(group="census", family=r["family"], name=r["hash"], file=r["file"], big=is_big(r))
               for r in csv.DictReader(open(RES / "c49_sample_enc.csv"))
               if r["group"] == "census" and r["kind"] == "unweighted" and r["hash"].startswith(NEAR4)]
        assert len(out) == 4, len(out)
        return out
    if name != "first18":
        sys.exit(f"no set {name}")
    out, seen = [], set()
    for r in csv.DictReader(open(RES / "c49_trialtest.csv")):
        if r["group"] == "maxcut" and r["name"] in MAXCUT12 and r["file"] not in seen:
            seen.add(r["file"])
            out.append(dict(group="maxcut", family=r["family"], name=r["name"], file=r["file"]))
    for r in csv.DictReader(open(RES / "c49_trialtest2.csv")):
        if r["family"] in HARD6 and r["file"] not in seen:
            seen.add(r["file"])
            out.append(dict(group="hard", family=r["family"], name=r["name"], file=r["file"]))
    assert len(out) == 18, len(out)
    return out


def load():
    return list(csv.DictReader(open(OUT))) if OUT.exists() else []


def do_run(a):
    if a.detach:  # its own session, with caffeinate tied to it (as c49_runs.py's batches)
        RAW.mkdir(parents=True, exist_ok=True)
        log = RAW / f"{a.set}.log"
        p = subprocess.Popen([sys.executable, "-I", str(Path(__file__).resolve()), "run", "--set", a.set, "--jobs",
                              str(a.jobs), "--max-load", str(a.max_load)] + (["--after", str(a.after)] if a.after else []),
                             stdout=open(log, "a"),
                             stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, start_new_session=True,
                             cwd=str(D.SOLVER))
        subprocess.Popen(["caffeinate", "-i", "-s", "-w", str(p.pid)], stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        (RAW / f"{a.set}.pid").write_text(str(p.pid))
        print(f"set {a.set} started, pid {p.pid}, log {log}")
        return 0
    if a.after:  # the previous batch first: two batches at once would share the cores
        print(f"waiting for pid {a.after} to end ({time.strftime('%H:%M:%S')})", flush=True)
        while True:
            try:
                os.kill(a.after, 0)
            except ProcessLookupError:
                break
            except PermissionError:
                pass
            time.sleep(30)
    limit = LIMITS[a.set]
    done = {(r["set"], r["file"], r.get("config") or "observe", r.get("seed") or "d") for r in load()}
    todo = [j for j in jobs_of(a.set) if (a.set, j[0]["file"], j[1], j[2]) not in done]
    # the large instances spread over the batch, at most BIG_AT_ONCE of their runs at a time
    bigs, rest = [j for j in todo if j[0].get("big")], [j for j in todo if not j[0].get("big")]
    todo = []
    while bigs or rest:
        todo += bigs[:BIG_AT_ONCE] + rest[:max(a.jobs - BIG_AT_ONCE, 1)]
        bigs, rest = bigs[BIG_AT_ONCE:], rest[max(a.jobs - BIG_AT_ONCE, 1):]
    big_slots = threading.BoundedSemaphore(BIG_AT_ONCE)
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    sha = D.sha(BIN)
    print(f"{len(todo)} runs, {BIN.name} {sha}, {a.jobs} at a time, at most {limit} s each "
          f"({time.strftime('%Y-%m-%d %H:%M:%S')})", flush=True)

    def job(j):
        if j[0].get("big"):
            with big_slots:
                return one(j)
        return one(j)

    def one(j):
        i, cfg, sd = j
        started = time.strftime("%Y-%m-%d %H:%M:%S")
        stem = Path(i["name"]).name.split(".wcnf")[0]
        tag = f"{stem}.{cfg}" + ("" if sd == "d" else f".s{sd}") + TAGS.get(a.set, "")
        outfile = RAW / "out" / f"{tag}.txt"
        path, tmp = R.materialize(i["file"], f"c39obsrun_{tag}")
        flags = (FLAGS if cfg == "observe" else []) + ([] if sd == "d" else [f"-rnd-seed={sd}"])
        try:
            row = R.run_one(BIN, path, flags, limit, outfile)
        finally:
            if tmp:
                path.unlink(missing_ok=True)
        text = outfile.read_text(errors="replace")
        end = re.findall(r"^c acdc-drop-end (\{.*\})", text, re.M)
        row.update(set=a.set, group=i["group"], family=i["family"], name=i["name"], file=i["file"], config=cfg, seed=sd,
                   binary_sha=sha, limit=limit, checks=len(re.findall(r"^c acdc-drop \{", text, re.M)),
                   drop_end=end[-1] if end else "", started=started, ended=time.strftime("%Y-%m-%d %H:%M:%S"))
        D.append(OUT, [row], FIELDS)
        print(f"  {i['family'][:12]:12s} {stem[:22]:22s} {cfg:7s} seed {sd} {row.get('status', ''):8s} user "
              f"{row.get('user')} conflicts {row.get('conflicts')} checks {row['checks']} ({time.strftime('%H:%M:%S')})",
              flush=True)

    P.wait_for_load(a.max_load)
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        list(ex.map(job, todo))
    print(f"ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return do_report(a)


def first_check(path):
    text = path.read_text(errors="replace") if path.exists() else ""
    m = re.search(r"^c acdc-drop (\{.*\})", text, re.M)
    return json.loads(m.group(1)) if m else None


def best_of(i, cfg, seed="d", suffix=""):
    """The last cost (o line) in a run's output."""
    stem = Path(i["name"]).name.split(".wcnf")[0]
    p = RAW / "out" / (f"{stem}.{cfg}" + ("" if seed == "d" else f".s{seed}") + suffix + ".txt")
    m = re.findall(r"^o (\d+)", p.read_text(errors="replace"), re.M) if p.exists() else []
    return m[-1] if m else ""


def report_pairs(a):
    """A set of pairs at the default seed (census22): each instance's two runs, its outcome and whether it gives a data
    point (MaxACDC reached its first check and at least one of the two solved it)."""
    by = defaultdict(dict)
    for r in load():
        if r["set"] == a.set:
            by[r["file"]][r["config"]] = r
    mib = lambda r: f"{int(r.get('rss') or 0) / 2**20:.0f}"  # noqa: E731
    points, insts = 0, instances(a.set)
    print("| family | instance | MaxCDCL s | MaxACDC observe s | checks | outcome (ratio) | same optimum | "
          "peak MiB (MaxCDCL / MaxACDC) | data point |")
    print("|---|---|---:|---:|---:|---|---|---|---|")
    for i in insts:
        b, c = by[i["file"]].get("base"), by[i["file"]].get("observe")
        if not (b and c):
            print(f"| {i['family'][:22]} | {i['name'][:10]} | {b['user'] if b else '-'} | {c['user'] if c else '-'} "
                  f"| | not run yet | | | |")
            continue
        sx, sy = b["status"] == "ok", c["status"] == "ok"
        tx, ty = float(b["user"] or 0), float(c["user"] or 0)
        ratio = f"{ty / tx:.2f}" if sx and sy and tx > 0 else ("only MaxACDC" if sy else (
            "only MaxCDCL" if sx else "neither"))
        sfx = TAGS.get(a.set, "")  # the rows do not keep the cost; the outputs do
        ob, oc = best_of(i, "base", suffix=sfx), best_of(i, "observe", suffix=sfx)
        same = ("yes" if ob == oc else f"NO ({ob} / {oc})") if sx and sy else "-"
        point = int(c["checks"] or 0) > 0 and (sx or sy)
        points += point
        tag = lambda r, t: f"{t:.1f}" if r["status"] == "ok" else f"{r['status']} {t:.0f}"  # noqa: E731
        print(f"| {i['family'][:22]} | {i['name'][:10]} | {tag(b, tx)} | {tag(c, ty)} | {c['checks']} | "
              f"{TR.judge(sx, tx, sy, ty)} ({ratio}) | {same} | {mib(b)} / {mib(c)} | {'yes' if point else 'no'} |")
    print(f"{points} data points from {len(insts)} instances: MaxACDC past its first check and at least one solver "
          f"done within {LIMITS[a.set]} s")
    return 0


def report_seeds(a):
    """The data points of a pair set over the three seeds: the outcome per seed (MaxACDC's time over MaxCDCL's; an
    unsolved run counts at its limit, which makes the ratio a bound) and the label (one outcome on every seed, else
    mixed)."""
    st = stored()
    print("| family | instance | default | seed 1 | seed 2 | over the seeds (geometric mean) |")
    print("|---|---|---|---|---|---|")
    for i in points_of(SEED_SETS[a.set]):
        outs, labels, ratios = [], set(), []
        for sd in ("d", "1", "2"):
            d = st.get((i["file"], sd), {})
            b, c = d.get("base"), d.get("acdc")
            if not (b and c):
                outs.append("-")
                continue
            sx, sy = b["status"] == "ok", c["status"] == "ok"
            tx, ty = float(b["user"] or 0), float(c["user"] or 0)
            cap = float(b.get("limit") or 300)
            r = (ty if sy else cap) / max(tx if sx else cap, 0.01)
            o = TR.judge(sx, tx, sy, ty)
            labels.add(o)
            ratios.append(r)
            outs.append(f"{o} {r:.2f}" + ("" if sx and sy else " (a bound)"))
        gm = math.exp(sum(math.log(x) for x in ratios) / len(ratios)) if ratios else 0
        lab = (labels.pop() + " on every seed") if len(labels) == 1 and len(ratios) == 3 else "mixed"
        print(f"| {i['family'][:22]} | {i['name'][:10]} | {' | '.join(outs)} | {lab} ({gm:.2f}) |")
    return 0


def do_report(a):
    if a.set in PAIR_SETS:
        return report_pairs(a)
    if a.set in SEED_SETS:
        return report_seeds(a)
    st = stored()
    rows = [r for r in load() if r["set"] == "first18"]
    print("| group | instance | MaxACDC observe s | conflicts as stored | checks | first check: reads, conflicts, "
          "literals (ours) | outcome by seed (MaxACDC / MaxCDCL time) |")
    print("|---|---|---:|---|---:|---|---|")
    for r in rows:
        stem = Path(r["name"]).name.split(".wcnf")[0]
        acdc_d = st.get((r["file"], "d"), {}).get("acdc")
        same = "yes" if acdc_d and str(acdc_d.get("conflicts")) == str(r["conflicts"]) else (
            "no answer stored" if not acdc_d else f"DIFFERENT ({acdc_d.get('conflicts')})")
        fc = first_check(RAW / "out" / f"{stem}.observe.txt")
        shares = (f"{100 * fc['cost_share']:.0f}%, {100 * fc['conflict_share']:.0f}%, {100 * fc['prop_share']:.1f}%"
                  if fc else "-")
        outs = []
        for seed in ("d", "1", "2"):
            d = st.get((r["file"], seed), {})
            b, c = d.get("base"), d.get("acdc")
            if b and c:
                sx, sy = b["status"] == "ok", c["status"] == "ok"
                tx, ty = float(b["user"] or 0), float(c["user"] or 0)
                o = TR.judge(sx, tx, sy, ty)
                ratio = f"{ty / tx:.2f}" if sx and sy and tx > 0 else ("only MaxACDC" if sy else (
                    "only MaxCDCL" if sx else "neither"))
                outs.append(f"{'default' if seed == 'd' else 'seed ' + seed}: {o} {ratio}")
        print(f"| {r['group']} | {r['family'][:20]} {stem[:20]} | {float(r['user'] or 0):.1f} ({r['status']}) | {same} | "
              f"{r['checks']} | {shares} | {'; '.join(outs)} |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("--set", default="first18")
    r.add_argument("--jobs", type=int, default=6)
    r.add_argument("--max-load", type=float, default=4.0)
    r.add_argument("--detach", action="store_true")
    r.add_argument("--after", type=int, default=0)
    rp = sub.add_parser("report")
    rp.add_argument("--set", default="first18")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
