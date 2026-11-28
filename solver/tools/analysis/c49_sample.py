#!/usr/bin/env python3
"""C49 (25 Nov): the sample of observations for C39's rule, stage 1: which instances get counting constraints.

    python3 -I tools/analysis/c49_sample.py draw               # stage 1's instances, results/c49_sample_draw.csv
    python3 -I tools/analysis/c49_sample.py extract            # their files from the collection's zips
    python3 -I tools/analysis/c49_sample.py enc [--jobs 6] [--only N] [--detach]   # the encoder on each, 3 s
    python3 -I tools/analysis/c49_sample.py report
    python3 -I tools/analysis/c49_sample.py run --stage quick|screen|arm|trial [--detach]   # stages 2 and 3

The user, 25 Nov: "So, the goal is to obtain a diverse set of easier but not too easy instances as the sample, then
run (W)MaxCDCL and (W)MaxACDC and collect observations. Once, we have enough data points, we can design a strategy",
then "Yes, draw the sample and bring the proposal". The observations are for the rule of C39's switch (PLAN.md, C39;
notes/paper.md, section 3): per instance, both solvers' outcomes and the trial's measures from the first minute.

An instance can inform the rule only when (1) the encoder writes counting constraints on it, (2) MaxCDCL needs more
than the trial's minute (the window's lower end: 2 minutes), and (3) both solvers can finish within the limit (20
minutes). (1) varies within a family: the encoder wrote nothing on the four listed `mpe` instances, yet the `mpe`
networks of C49's gains check get constraints and gain (0.50 of WMaxCDCL's time). So stage 1 checks the encoder
instance by instance over every family; stage 2 (a (W)MaxCDCL screen of 20 minutes) finds (2) and (3).

The draw (deterministic, no seed):
  - census: for each family and kind of the evaluations' exact tracks (C35's census, 2019 to 2026, with C49's lists'
    filters; c49_lists.instances()) that has solved instances (a known optimum), up to PER_FAMILY of them at evenly
    spaced ranks of their size (hard plus soft clauses); files over MAX_XZ_MIB MiB compressed are left out first (each
    would need a lane of its own, and none of them is easy);
  - anchors: the instances of C49's gains check (results/c49_gains.csv; their (W)MaxCDCL reference from
    c49_gains.sample()) that (W)MaxCDCL solved within the window, up to PER_FAMILY per set at evenly spaced ranks of
    that time: the known gains, so that the sample holds instances where the constraints are known to help.
Stage 1 runs the frozen builds of C49's batches (results/raw/c49_runs/bin/, the final release builds), MaxACDC on
unweighted and WMaxACDC on weighted instances, with the default switches and the default seed, as C49's encoder check
did: 3 s of CPU, then 30 and 120 s when the encoder has not run. Lanes by text size as in c49_runs.py. Rows go to
results/c49_sample_enc.csv, outputs to results/raw/c49_sample/ (not committed).
"""
import argparse
import csv
import json
import time
import subprocess
import sys
import threading
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c49_enccheck as B  # noqa: E402
import c49_gains as G  # noqa: E402
import c49_lists as L  # noqa: E402
import c49_runs as R  # noqa: E402

RES = D.RES
RAW = RES / "raw" / "c49_sample"
DRAW = RES / "c49_sample_draw.csv"
ENC = RES / "c49_sample_enc.csv"
ZIPS = D.REPO / "data" / "mse" / "collection"
FILES = ZIPS / "files"
PER_FAMILY = 6
MAX_XZ_MIB = 50
WINDOW = (120, 1200)  # (W)MaxCDCL's CPU seconds: more than the trial's minute, within the 20-minute limit
DFIELDS = ["stratum", "family", "kind", "hash", "file", "size", "xz_bytes", "zip", "reference_s"]


def zip_index():
    """hash -> (zip, compressed bytes), from the zips' directories (cached in RAW)."""
    cache = RAW / "zip_index.tsv"
    if not cache.exists():
        RAW.mkdir(parents=True, exist_ok=True)
        lines = []
        for z in sorted(ZIPS.glob("*.zip")):
            out = subprocess.run(["unzip", "-l", str(z)], capture_output=True, text=True, check=True).stdout
            for ln in out.splitlines()[3:]:
                t = ln.split()
                if len(t) == 4 and t[3].endswith(".wcnf.xz"):
                    lines.append(f"{t[3].split('.')[0]}\t{z.name}\t{t[0]}")
        cache.write_text("\n".join(lines) + "\n")
    idx = {}
    for ln in cache.read_text().splitlines():
        h, z, n = ln.split("\t")
        idx.setdefault(h, (z, int(n)))
    return idx


def spread(items, k, key):
    """Up to k items at evenly spaced ranks of key."""
    items = sorted(items, key=key)
    if len(items) <= k:
        return items
    return [items[int((j + 0.5) * len(items) / k)] for j in range(k)]


def do_draw(a):
    if DRAW.exists():
        sys.exit(f"{DRAW} exists: the draw is not changed once written")
    idx = zip_index()
    rows = []
    for (family, kind), insts in sorted(L.instances().items()):
        sol = [i for i in insts if i["status"] == "solved" and i["hash"] in idx
               and idx[i["hash"]][1] <= MAX_XZ_MIB * 2**20]
        for i in spread(sol, PER_FAMILY, key=lambda i: (i["hard"] + i["soft"], i["hash"])):
            z, n = idx[i["hash"]]
            rows.append(dict(stratum="census", family=family, kind=kind, hash=i["hash"],
                             file=f"data/mse/collection/files/{i['hash']}.wcnf.xz", size=i["hard"] + i["soft"],
                             xz_bytes=n, zip=z, reference_s=""))
    sets = defaultdict(list)
    for s, solver, file, old, base in G.sample():
        if G.ok(base) and WINDOW[0] <= float(base["user"]) <= WINDOW[1]:
            sets[s].append((file, solver, float(base["user"])))
    for s, items in sorted(sets.items()):
        for file, solver, t in spread(items, PER_FAMILY, key=lambda x: (x[2], x[0])):
            rows.append(dict(stratum="anchor", family=f"gains-{s}", kind="unweighted" if solver == "maxacdc" else
                             "weighted", hash=Path(file).name, file=file, size="", xz_bytes="", zip="",
                             reference_s=f"{t:.1f}"))
    with open(DRAW, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=DFIELDS)
        w.writeheader()
        w.writerows(rows)
    c = Counter((r["stratum"], r["kind"]) for r in rows)
    fams = len({(r["family"], r["kind"]) for r in rows if r["stratum"] == "census"})
    xz = sum(int(r["xz_bytes"] or 0) for r in rows)
    print(f"{len(rows)} instances ({dict(c)}), {fams} families of the census, {xz / 2**30:.1f} GiB compressed")
    return 0


def draw():
    return list(csv.DictReader(open(DRAW)))


def do_extract(a):
    todo = defaultdict(list)
    for r in draw():
        if r["stratum"] == "census" and not (D.REPO / r["file"]).exists():
            todo[r["zip"]].append(f"{r['hash']}.wcnf.xz")
    FILES.mkdir(parents=True, exist_ok=True)
    for z, names in sorted(todo.items()):
        names = sorted(set(names))  # a file listed in both tracks is drawn twice
        for k in range(0, len(names), 200):
            subprocess.run(["unzip", "-q", "-n", "-j", str(ZIPS / z)] + names[k:k + 200] + ["-d", str(FILES)],
                           check=True)
        print(f"{z}: {len(names)} files", flush=True)
    missing = [r["file"] for r in draw() if not (D.REPO / r["file"]).exists()]
    print(f"missing after extraction: {len(missing)}")
    return 1 if missing else 0


def do_enc(a):
    if a.detach:  # its own session, with caffeinate tied to it (more than an hour)
        RAW.mkdir(parents=True, exist_ok=True)
        log = RAW / "enc.log"
        p = subprocess.Popen([sys.executable, "-I", str(Path(__file__).resolve()), "enc", "--jobs", str(a.jobs),
                              "--max-load", str(a.max_load)], stdout=open(log, "a"), stderr=subprocess.STDOUT,
                             stdin=subprocess.DEVNULL, start_new_session=True, cwd=str(D.SOLVER))
        subprocess.Popen(["caffeinate", "-i", "-s", "-w", str(p.pid)], stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        (RAW / "enc.pid").write_text(str(p.pid))
        print(f"stage 1 started, pid {p.pid}, log {log}")
        return 0
    rows = draw()
    size = B.text_sizes(rows)
    bins = R.frozen()
    solver_bin = {"maxacdc": bins["unweighted"], "wmaxacdc": bins["weighted"]}
    B.RAW, B.WANT = RAW, {s: D.sha(b) for s, b in solver_bin.items()}
    B.TMP = R.TMP.parent / "c49_sample_tmp"
    done = {(r["kind"], r["hash"]) for r in csv.DictReader(open(ENC))} if ENC.exists() else set()
    jobs = [dict(r, list="sample", group=r["stratum"], text_bytes=size[r["file"]], solver=B.SOLVER_OF[r["kind"]])
            for r in rows if (r["kind"], r["hash"]) not in done]
    if a.only:  # a smoke test on the first few, smallest first; its rows count as stage 1's
        jobs = sorted(jobs, key=lambda j: j["text_bytes"])[:a.only]
    lock = threading.Lock()

    def job(j):
        row = B.task(solver_bin, j)
        row["group"] = j["stratum"]
        with lock:
            D.append(ENC, [row], B.FIELDS)
        print(f"  {j['family'][:30]:30s} {j['kind'][:3]} {j['hash'][:10]:10s} {row.get('status', '')[:10]:10s} "
              f"counting {row.get('counting', '')} units {row.get('units', '')} time {row.get('time', '')}",
              flush=True)

    P.wait_for_load(a.max_load)
    print(f"{len(jobs)} instances, {', '.join(b.name for b in solver_bin.values())}", flush=True)
    for lane, _, par in R.LANES:
        todo = sorted((j for j in jobs if R.lane_of(j["text_bytes"]) == lane), key=lambda j: -j["text_bytes"])
        if todo:
            with ThreadPoolExecutor(max_workers=min(par, a.jobs)) as ex:
                list(ex.map(job, todo))
    return do_report(a)


def do_report(a):
    rows = list(csv.DictReader(open(ENC))) if ENC.exists() else []
    cons = [r for r in rows if has_constraints(r)]
    fams = Counter((r["family"], r["kind"][:3]) for r in cons)
    print(f"{len(rows)} instances checked; constraints (either way of writing them) on {len(cons)}, in {len(fams)} "
          f"families; quick pass: {len(constrained()) if rows else 0} instances")
    return 0


# --- stages 2 and 3: the observations --------------------------------------------------------------------------------
#
# Stage 2: (W)MaxCDCL, the frozen build without switches (c49_runs.py's `base`), the default seed. First the quick
# pass, 2 minutes on constrained() (stage 1's instances with constraints that it did not show too easy, up to 3 per
# family); then the screen, 20 minutes on up to 2 per family of those the quick pass left unsolved. The window keeps
# those the screen solves in 2 to 20 minutes; its runs are the MaxCDCL observations. Stage 3 (arm, trial): (W)MaxACDC with the
# default switches, 20 minutes, on the window's instances; then C39's one-minute trial in observe mode on the
# unweighted ones (c49_runs.py's TRIAL_FLAGS; WMaxACDC has no trial yet). Lanes and the memory guard as in c49_runs.py.

RUNS = RES / "c49_sample_runs.csv"
NEAR_S = 20  # stage 1's solve time above which an instance may still be in the window for MaxCDCL
PER_FAMILY_QUICK = 3  # instances per family in the quick pass
PER_FAMILY_SCREEN = 2  # instances per family in the 20-minute screen
TRIALS = RES / "c49_sample_trials.csv"
LIMIT = 1200
RFIELDS = ["stage", "stratum", "family", "kind", "hash", "config", "binary_sha", "limit", "status", "exit_code", "user",
           "real", "rss", "conflicts", "best", "lb", "o_trace", "lb_trace", "model_error", "guard", "enc", "started",
           "ended"]
TFIELDS = ["stage", "stratum", "config"] + [f for f in R.TFIELDS if f != "batch"]


def has_constraints(e):
    """The encoder wrote constraints, in either of its two ways: as a single clause (the summary's `one_clause`: the
    constraint's count is empty, so it is its guard alone) or with a counting form (`counting`). 25 Nov: on the gains
    check's `mpe` networks, which gain, every constraint is a single clause."""
    return e.get("counting") not in ("", None) and (int(e["counting"] or 0) + int(e["one_clause"] or 0)) > 0


def constrained():
    """Stage 1's instances with constraints that stage 1 did not show too easy: not solved there, or solved after
    more than NEAR_S s (MaxCDCL may then need more than the window's 2 minutes); up to PER_FAMILY_QUICK per family
    and kind, at evenly spaced ranks of their size (anchors by their reference time, as drawn)."""
    enc = {(r["kind"], r["hash"]): r for r in csv.DictReader(open(ENC))}
    groups, seen = defaultdict(list), set()
    for r in draw():
        e = enc.get((r["kind"], r["hash"]))
        if not e or not has_constraints(e) or (r["kind"], r["hash"]) in seen:
            continue
        if e["status"] == "ok" and float(e["user"] or 0) <= NEAR_S:
            continue
        seen.add((r["kind"], r["hash"]))
        groups[(r["family"], r["kind"])].append(dict(r, text_bytes=int(e["text_bytes"] or 0)))
    out = []
    for key, items in sorted(groups.items()):
        out += spread(items, PER_FAMILY_QUICK, key=lambda i: (int(i["size"] or 0), float(i["reference_s"] or 0),
                                                              i["hash"]))
    return out


def runs(config):
    return {(r["kind"], r["hash"]): r for r in csv.DictReader(open(RUNS)) if r["config"] == config} \
        if RUNS.exists() else {}


def unsolved_quick():
    """The quick pass's instances that MaxCDCL did not solve in 2 minutes, up to PER_FAMILY_SCREEN per family."""
    quick = runs("base2m")
    groups = defaultdict(list)
    for i in constrained():
        q = quick.get((i["kind"], i["hash"]))
        if q and q["status"] != "ok":
            groups[(i["family"], i["kind"])].append(i)
    out = []
    for key, items in sorted(groups.items()):
        out += spread(items, PER_FAMILY_SCREEN, key=lambda i: (int(i["size"] or 0), float(i["reference_s"] or 0),
                                                               i["hash"]))
    return out


def window():
    base = runs("base")
    out = []
    for i in constrained():
        b = base.get((i["kind"], i["hash"]))
        if b and b["status"] == "ok" and WINDOW[0] <= float(b["user"]) <= WINDOW[1]:
            out.append(i)
    return out


def do_run(a):
    if a.detach:  # its own session, with caffeinate tied to it
        RAW.mkdir(parents=True, exist_ok=True)
        log = RAW / f"{a.stage}.log"
        p = subprocess.Popen([sys.executable, "-I", str(Path(__file__).resolve()), "run", "--stage", a.stage,
                              "--max-load", str(a.max_load)], stdout=open(log, "a"), stderr=subprocess.STDOUT,
                             stdin=subprocess.DEVNULL, start_new_session=True, cwd=str(D.SOLVER))
        subprocess.Popen(["caffeinate", "-i", "-s", "-w", str(p.pid)], stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        (RAW / f"{a.stage}.pid").write_text(str(p.pid))
        print(f"stage {a.stage} started, pid {p.pid}, log {log}")
        return 0
    bins = R.frozen()
    if a.stage == "quick":
        insts, cfg, flags, limit, out, fields = constrained(), "base2m", R.CONFIGS["base"], WINDOW[0], RUNS, RFIELDS
    elif a.stage == "screen":
        insts, cfg, flags, limit, out, fields = unsolved_quick(), "base", R.CONFIGS["base"], LIMIT, RUNS, RFIELDS
    elif a.stage == "arm":
        insts, cfg, flags, limit, out, fields = window(), "acdc", R.CONFIGS["acdc"], LIMIT, RUNS, RFIELDS
    else:
        insts = [i for i in window() if i["kind"] == "unweighted"]
        cfg, flags, limit, out, fields = "trial", R.TRIAL_FLAGS, R.TRIAL_SECONDS + 1, TRIALS, TFIELDS
    done = {(r["kind"], r["hash"], r["config"]) for r in csv.DictReader(open(out))} if out.exists() else set()
    todo = [i for i in insts if (i["kind"], i["hash"], cfg) not in done]
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    lock = threading.Lock()

    def job(i):
        started = time.strftime("%Y-%m-%d %H:%M:%S")
        outfile = RAW / "out" / f"{i['kind']}_{i['hash']}.{cfg}.txt"
        path, tmp = R.materialize(i["file"], f"sample_{cfg}_{i['kind']}_{i['hash']}")
        try:
            row = R.run_one(bins[i["kind"]], path, flags, limit, outfile)
        finally:
            if tmp:
                path.unlink(missing_ok=True)
        row.update(stage=a.stage, stratum=i["stratum"], family=i["family"], kind=i["kind"], hash=i["hash"],
                   config=cfg, binary_sha=D.sha(bins[i["kind"]]), limit=limit, started=started,
                   ended=time.strftime("%Y-%m-%d %H:%M:%S"))
        if cfg == "trial":
            t = R.trial_of(outfile.read_text())
            row.update(constraints=t.get("constraints", ""), constraints_broken=t.get("constraints_broken", ""),
                       share_both=t.get("share_both", ""), last_ub=t.get("last_ub", ""),
                       probes=" ".join(map(str, t.get("probes", []))), trial=json.dumps(t) if t else "")
        with lock:
            D.append(out, [row], fields)
        print(f"  {i['family'][:28]:28s} {i['kind'][:3]} {i['hash'][:10]:10s} {cfg:5s} {row.get('status', ''):12s} "
              f"user {row.get('user')} best {row.get('best', '')} rss {int(row.get('rss') or 0) / 2**20:.0f} MiB "
              f"({time.strftime('%H:%M:%S')})", flush=True)

    P.wait_for_load(a.max_load)
    print(f"stage {a.stage}: {len(todo)} runs ({len(insts)} instances), {cfg}, {limit} s "
          f"({time.strftime('%Y-%m-%d %H:%M:%S')})", flush=True)
    for lane, _, par in R.LANES:
        lane_todo = sorted((i for i in todo if R.lane_of(i["text_bytes"]) == lane), key=lambda i: -i["text_bytes"])
        if lane_todo:
            print(f"lane {lane}: {len(lane_todo)} runs, {par} at a time ({time.strftime('%H:%M:%S')})", flush=True)
            with ThreadPoolExecutor(max_workers=par) as ex:
                list(ex.map(job, lane_todo))
    print(f"stage {a.stage} ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    sub.add_parser("draw")
    sub.add_parser("extract")
    e = sub.add_parser("enc")
    e.add_argument("--jobs", type=int, default=6)
    e.add_argument("--max-load", type=float, default=4.0)
    e.add_argument("--only", type=int, default=0)
    e.add_argument("--detach", action="store_true")
    sub.add_parser("report")
    r = sub.add_parser("run")
    r.add_argument("--stage", choices=["quick", "screen", "arm", "trial"], required=True)
    r.add_argument("--max-load", type=float, default=4.0)
    r.add_argument("--detach", action="store_true")
    a = ap.parse_args(argv[1:])
    return {"draw": do_draw, "extract": do_extract, "enc": do_enc, "report": do_report,
            "run": do_run}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
