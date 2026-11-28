#!/usr/bin/env python3
"""C39, C49 (25 Nov): a first test of the trial on easier instances: does a measure of the one-minute trial tell the
instances where the constraints gain from those where they lose?

    python3 -I tools/analysis/c49_trialtest.py [--sample first|second] list
    python3 -I tools/analysis/c49_trialtest.py run [--only all|trial|pairs] [--jobs 6] [--detach]   # identity first
    python3 -I tools/analysis/c49_trialtest.py report

The user, 25 Nov: "Why not collect only a sample of easier instances first and see if the approach works with some
reasonable accuracy? I want to avoid yet another lengthy run until we are still designing things", then "Yes, run it".

The sample: 48 unweighted instances that stored runs show solved within about 3 minutes (WMaxACDC has no trial yet):
  - maxcut: the 21 Max-Cut instances of C35's 5-minute screen (results/c35_screen.csv) that one of the two solvers
    solved, less the two solved in under a second: the 10 HanLin spin glasses and t5pm3-7777 (mostly gains there) and
    the 10 Biq Mac pm1s_100 graphs (mostly losses or even there);
  - hard: 27 instances of 17 families with hard clauses, up to 3 per family, on which the encoder writes constraints
    and MaxACDC solved them in 5 to 180 s (C49's encoder checks: results/c49_sample_enc.csv, c49_enccheck.csv,
    c51_yield_enccheck.csv).
Runs: the frozen release builds of C49's batches (c49_runs.py), the default seed; `base` (no switches: MaxCDCL's search)
and `acdc` (the default switches) to the end, at most 300 s of CPU, the two of an instance started together; then the
trial (c49_runs.TRIAL_FLAGS: the default switches, -acdc-trial=60 -acdc-trial-observe -acdc-trial-probes=1000), 61 s.
First c49_runs.py's identity check: the trial must leave MaxCDCL's search unchanged, else nothing more runs. Rows in
results/c49_trialtest.csv; outputs in results/raw/c49_trialtest/out/ (not committed).

The report: per instance the outcome by C35's rule (c35_trial.judge: gain when MaxACDC takes at most 0.9 of MaxCDCL's
time or solves alone, loss at 1.1 or more or when only MaxCDCL solves, even between, open when neither solves) and the
trial's measures as in C39's calibration (the conflict share; the probes the constraints closed in the opening's
failed caps, under the last upper bound, and both); per measure and group, the chance that a gain has the higher value
and the fewest errors of one threshold (c35_trial.separation). Instances that MaxCDCL solves in under 10 s are shown
but left out of the measures: there the time ratio is mostly the encoder's and the process's start.
"""
import argparse
import csv
import json
import subprocess
import sys
import threading
import time
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c35_trial as TR  # noqa: E402
import c49_enccheck as B  # noqa: E402
import c49_runs as R  # noqa: E402

RES = D.RES
RAW = RES / "raw" / "c49_trialtest"
OUT = RES / "c49_trialtest.csv"
LIMIT = 300
SHORT_S = 10
FIELDS = ["group", "family", "name", "file", "config", "binary_sha", "limit", "status", "exit_code", "user", "real",
          "rss", "conflicts", "best", "model_error", "guard", "enc", "trial", "started", "ended"]


def has_constraints(e):
    return e.get("counting") not in ("", None) and (int(e["counting"] or 0) + int(e["one_clause"] or 0)) > 0


SAMPLE = "first"
TRIAL_CAP = 300  # 25 Nov: a trial run stops after its line (c49_runs.run_one's stop_on); this caps a slow start


def sample():
    return sample_second() if SAMPLE == "second" else sample_first()


def sample_second():
    """The second sample (25 Nov; the user: "Yes, run step 1"): one instance per family with hard clauses, the 57
    unweighted families outside Max-Cut on which stage 1 found constraints, each family's largest candidate of
    c49_sample.constrained() (the most likely to outlast the trial's minute; the first sample's were too easy)."""
    import c49_sample as S
    groups = defaultdict(list)
    for i in S.constrained():
        if i["kind"] == "unweighted" and i["stratum"] == "census" and i["family"] != "max-cut":
            groups[i["family"]].append(i)
    out = []
    for f, items in sorted(groups.items()):
        i = max(items, key=lambda x: (int(x["size"] or 0), x["hash"]))
        out.append(dict(group="hard", family=f, name=i["hash"], file=i["file"]))
    return out


def sample_first():
    out = []
    screen = defaultdict(dict)
    for r in csv.DictReader(open(RES / "c35_screen.csv")):
        screen[r["instance"]][r["config"]] = r
    for p, d in sorted(screen.items()):
        a, c = d.get("maxacdc"), d.get("maxcdcl")
        if not (a and c) or not (a["status"] == "ok" or c["status"] == "ok"):
            continue
        if max(float(a["user"]) if a["status"] == "ok" else 0, float(c["user"]) if c["status"] == "ok" else 0) < 1:
            continue  # solved in under a second by both
        out.append(dict(group="maxcut", family=a["family"], name=Path(p).name, file=p))
    files = {r["hash"]: r["file"] for r in csv.DictReader(open(RES / "c49_lists.csv"))}
    files.update({r["hash"]: r["file"] for r in csv.DictReader(open(RES / "c49_sample_draw.csv"))})
    cand = {}
    for f in ("c49_sample_enc.csv", "c49_enccheck.csv", "c51_yield_enccheck.csv"):
        for r in csv.DictReader(open(RES / f)):
            if (r["kind"] == "unweighted" and has_constraints(r) and r["status"] == "ok"
                    and 5 <= float(r["user"] or 0) <= 180 and r["hash"] in files):
                cand.setdefault(r["hash"], (r["family"], float(r["user"])))
    fam = defaultdict(list)
    for h, (f, u) in cand.items():
        fam[f].append((u, h))
    for f, items in sorted(fam.items()):
        items.sort()
        if len(items) > 3:
            items = [items[int((j + 0.5) * len(items) / 3)] for j in range(3)]
        for u, h in items:
            out.append(dict(group="hard", family=f, name=h, file=files[h]))
    return out


def load():
    return list(csv.DictReader(open(OUT))) if OUT.exists() else []


def do_list(a):
    s = sample()
    print(f"{len(s)} instances: {dict(Counter(i['group'] for i in s))}, "
          f"{len({i['family'] for i in s if i['group'] == 'hard'})} families with hard clauses")
    for i in s:
        print(f"  {i['group']:6s} {i['family'][:34]:34s} {i['name'][:34]}")
    return 0


def do_run(a):
    if a.detach:
        RAW.mkdir(parents=True, exist_ok=True)
        log = RAW / "run.log"
        p = subprocess.Popen([sys.executable, "-I", str(Path(__file__).resolve()), "--sample", a.sample, "run",
                              "--max-load", str(a.max_load), "--jobs", str(a.jobs), "--only", a.only, "--group", a.group],
                             stdout=open(log, "a"), stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                             start_new_session=True, cwd=str(D.SOLVER))
        subprocess.Popen(["caffeinate", "-i", "-s", "-w", str(p.pid)], stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        (RAW / "run.pid").write_text(str(p.pid))
        print(f"started, pid {p.pid}, log {log}")
        return 0
    if not R.IDENTITY.exists():
        print(f"identity check ({time.strftime('%H:%M:%S')})", flush=True)
        rc = subprocess.run([sys.executable, "-I", str(HERE / "c49_runs.py"), "identity", "--max-load",
                             str(a.max_load), "--jobs", str(a.jobs)], cwd=str(D.SOLVER)).returncode
        if rc != 0:
            print("the identity check failed: the trial changes MaxCDCL's search; no runs", flush=True)
            return 1
    verdicts = Counter(r["verdict"] for r in csv.DictReader(open(R.IDENTITY)))
    if set(verdicts) != {"same"}:
        print(f"identity: {dict(verdicts)}; no runs", flush=True)
        return 1
    print(f"identity: {dict(verdicts)}", flush=True)
    bins = R.frozen()
    binary = bins["unweighted"]
    s = [i for i in sample() if a.group in ("all", "outlast", i["group"])]  # 25 Nov: "run the pairs on the 21 Max-Cut instances"
    if a.group == "outlast":  # the instances whose trial ran its whole minute (the trial line's "over": 1)
        over = {r["file"] for r in load() if r["config"] == "trial" and r["trial"] and json.loads(r["trial"]).get("over")}
        s = [i for i in s if i["file"] in over]
    size = B.text_sizes([dict(file=i["file"]) for i in s])
    done = {(r["file"], r["config"]) for r in load()}
    flags = {"base": (R.CONFIGS["base"], LIMIT), "acdc": (R.CONFIGS["acdc"], LIMIT),
             "trial": (R.TRIAL_FLAGS, TRIAL_CAP)}
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    lock = threading.Lock()

    def job(t):
        i, cfg = t
        started = time.strftime("%Y-%m-%d %H:%M:%S")
        outfile = RAW / "out" / f"{Path(i['name']).name}.{cfg}.txt"
        path, tmp = R.materialize(i["file"], f"trialtest_{Path(i['name']).name}_{cfg}")
        try:
            fl, lim = flags[cfg]
            row = R.run_one(binary, path, fl, lim, outfile, stop_on="c acdc-trial " if cfg == "trial" else None)
        finally:
            if tmp:
                path.unlink(missing_ok=True)
        t_ = R.trial_of(outfile.read_text()) if cfg == "trial" else {}
        row.update(group=i["group"], family=i["family"], name=i["name"], file=i["file"], config=cfg,
                   binary_sha=D.sha(binary), limit=flags[cfg][1], trial=json.dumps(t_) if t_ else "",
                   started=started, ended=time.strftime("%Y-%m-%d %H:%M:%S"))
        with lock:
            D.append(OUT, [row], FIELDS)
        print(f"  {i['family'][:24]:24s} {Path(i['name']).name[:26]:26s} {cfg:5s} {row.get('status', ''):10s} "
              f"user {row.get('user')} ({time.strftime('%H:%M:%S')})", flush=True)

    P.wait_for_load(a.max_load)
    stages = {"all": (("base", "acdc"), ("trial",)), "trial": (("trial",),), "pairs": (("base", "acdc"),)}[a.only]
    for cfgs in stages:
        todo = [(i, c) for i in s for c in cfgs if (i["file"], c) not in done]
        print(f"{'/'.join(cfgs)}: {len(todo)} runs ({time.strftime('%H:%M:%S')})", flush=True)
        for lane, _, par in R.LANES:
            lt = [t for t in todo if R.lane_of(size[t[0]["file"]]) == lane]
            if lt:
                with ThreadPoolExecutor(max_workers=min(par, a.jobs)) as ex:
                    list(ex.map(job, lt))
    print(f"ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return do_report(a) if a.only != "trial" else 0


def closed(a):
    return 100 * (a[1] + a[2] + a[3]) / a[0] if a and a[0] else None


def do_report(a):
    rows = load()
    by = defaultdict(dict)
    for r in rows:
        by[r["file"]][r["config"]] = r
    meas = defaultdict(list)  # (group, measure) -> [(outcome, value)]
    print("| group | family | instance | MaxCDCL s | MaxACDC s | ratio | outcome | conflict share | probes closed: "
          "failed caps, last UB, both |")
    print("|---|---|---|---:|---:|---:|---|---:|---|")
    for i in sample():
        d = by.get(i["file"], {})
        b, c, t = d.get("base"), d.get("acdc"), d.get("trial")
        if not (b and c):
            continue
        sx, sy = b["status"] == "ok", c["status"] == "ok"
        tx, ty = float(b["user"] or 0), float(c["user"] or 0)
        o = TR.judge(sx, tx, sy, ty)
        ratio = f"{ty / tx:.2f}" if sx and sy and tx > 0 else "-"
        tj = json.loads(t["trial"]) if t and t["trial"] else {}
        vals = {}
        if tj:
            vals["conflict share"] = 100 * tj.get("share_both", 0)
            fc, lu = tj.get("probes_failed_caps"), tj.get("probes_last_ub")
            vals["probes: failed caps"] = closed(fc)
            vals["probes: last upper bound"] = closed(lu)
            if fc and lu:
                vals["probes: both"] = closed([x + y for x, y in zip(fc, lu)])
        short = sx and tx < SHORT_S
        if not short and o != "open":
            for k, v in vals.items():
                if v is not None:
                    meas[(i["group"], k)].append((o, v))
                    meas[("all", k)].append((o, v))
        f = lambda v: f"{v:.1f}" if v is not None else "-"  # noqa: E731
        print(f"| {i['group']} | {i['family'][:28]} | {Path(i['name']).name[:28]} | {f(tx) if sx else 'not'} | "
              f"{f(ty) if sy else 'not'} | {ratio} | {o}{' (short)' if short else ''} | {f(vals.get('conflict share'))} | "
              f"{f(vals.get('probes: failed caps'))}, {f(vals.get('probes: last upper bound'))}, "
              f"{f(vals.get('probes: both'))} |")
    print("\n| group | measure | gains against | gains, others | chance a gain has the higher value | fewest errors | "
          "at thresholds |")
    print("|---|---|---|---:|---:|---:|---|")
    for (g, k), vals in sorted(meas.items()):
        for rest, ng, nr, auc, err, t0, t1 in TR.separation(vals):
            print(f"| {g} | {k} | {rest} | {ng}, {nr} | {auc:.2f} | {err} | {t0:.1f} to {t1:.1f} |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--sample", choices=["first", "second"], default="first")
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("list")
    r = sub.add_parser("run")
    r.add_argument("--max-load", type=float, default=4.0)
    r.add_argument("--detach", action="store_true")
    r.add_argument("--jobs", type=int, default=6)  # 25 Nov: 1 while another session's gate holds the load up
    r.add_argument("--only", choices=["all", "trial", "pairs"], default="all")
    r.add_argument("--group", choices=["all", "maxcut", "hard", "outlast"], default="all")  # the trials need no quiet machine
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    global SAMPLE, OUT, RAW
    if a.sample == "second":  # its own rows and outputs
        SAMPLE, OUT, RAW = "second", RES / "c49_trialtest2.csv", RES / "raw" / "c49_trialtest2"
    return {"list": do_list, "run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
