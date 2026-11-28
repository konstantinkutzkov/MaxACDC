#!/usr/bin/env python3
"""C52 (27 Nov): running times of -acdc-encode-after, our constraints after MaxCDCL's simplification, against the
current place and MaxCDCL (notes/c52_design.md, the experiment after checks 1 to 4).

    python3 -I tools/analysis/c52_runs.py run [--jobs 6] [--after <pid>] [--detach]
    python3 -I tools/analysis/c52_runs.py report

The user, 27 Nov: "yes, this is the goal, to improve the running time. So yes, report running times". The release
build maxacdc/code/simp/maxacdc_release (440dea0f4135; without the switch its search is the frozen build's, check 1).
Instances with stored times of MaxCDCL and of MaxACDC at the current place on three seeds (results/c39_observe_runs.csv,
c49_trialtest*.csv, c49_seedcheck.csv; tools/analysis/c39_observe_runs.py, stored()), each with the limit of its stored
runs:
  - the losses: railway-timetabling and bcp (3600 s; stored on the default seed only, so MaxCDCL and the current place
    also run on seeds 1 and 2), minimizing-pentagons, phylogenetic-trees, Max-Cut 1aa2db9488,
    program-disambiguation ae0dee32c8 (600 s), tpr and pm1s_100.0 (300 s);
  - the gains, which must stay: ihs-pathological (600 s), spinglass5_3, spinglass5_6, circuit-debugging (300 s).
MaxACDC at the new place runs with the default switches, -acdc-encode-after and -acdc-drop-observe, on the default
seed and seeds 1 and 2. The stored runs at the current place used the observe mode on seeds 1 and 2 of the Max-Cut and
census instances and none on the rest; it adds about 2 to 3% to MaxACDC's time. The large instances (phylogenetic-trees,
circuit-debugging) run at most two at a time; the longest jobs start first. Rows in results/c52_runs.csv; outputs in
results/raw/c52_runs/out/ (not committed).
"""
import argparse
import csv
import math
import os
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
import c39_observe_runs as O  # noqa: E402
import c49_runs as R  # noqa: E402

RES = D.RES
OUT = RES / "c52_runs.csv"
RAW = RES / "raw" / "c52_runs"
BIN = D.SOLVER / "maxacdc" / "code" / "simp" / "maxacdc_release"
F = "data/mse/collection/files/{}.wcnf.xz"
MC = "data/mse/maxcut/maxsat_instances/master_set/unweighted/maxcut/spinGlass/HanLin/{}.pm3.wcnf"
INSTANCES = [  # (family, file, limit, kind, large)
    ("railway-timetabling", F.format("085bf43f01b852422f2804e3cfadc3e5"), 3600, "loss", False),
    ("bcp", F.format("c93d228053502299c82449e0f616ed0b"), 3600, "loss", False),
    ("minimizing-pentagons", F.format("6bafa65addb12024fbe9cfa24d0a60b9"), 600, "loss", False),
    ("phylogenetic-trees", F.format("a888a7e5f20f5d4720be9828941a86eb"), 600, "loss", True),
    ("max-cut", F.format("1aa2db9488acc29d56355b43647a7bd3"), 600, "loss", False),
    ("program-disambiguation", F.format("ae0dee32c8c3a48486e3511433d3d1f3"), 600, "loss", False),
    ("tpr", F.format("2b0032a6464cb7e491970883dd0cfce1"), 300, "loss", False),
    ("pm1s", "data/converted/data/biqmac/all/mac/rudy/pm1s_100.0.wcnf", 300, "loss", False),
    ("ihs-pathological", F.format("5f89487e224a81becab65339a007081c"), 600, "gain", False),
    ("spin glass", MC.format("spinglass5_3"), 300, "gain", False),
    ("spin glass", MC.format("spinglass5_6"), 300, "gain", False),
    ("circuit-debugging", F.format("a2bc02ec50e92e85b7218f2afe7fd2b7"), 300, "gain", True),
]
SEEDS = ("d", "1", "2")
FLAGS = {"after": list(E.DEFAULT) + ["-acdc-encode-after", "-acdc-drop-observe"],
         "observe": list(E.DEFAULT) + ["-acdc-drop-observe"], "base": [],
         # C53, step 2 (27 Nov): the first loop with MaxACDC's switches, and MaxCDCL with the loop's rules alone
         "loop": list(E.DEFAULT) + ["-acdc-preprocess", "-acdc-drop-observe"], "mloop": ["-acdc-preprocess"]}
FIELDS = ["family", "file", "kind", "config", "seed", "binary_sha", "limit", "status", "exit_code", "user", "real", "rss",
          "conflicts", "started", "ended"]


def stem(file):
    return Path(file).name.split(".wcnf")[0]


def jobs():
    out = []
    for fam, f, lim, kind, big in INSTANCES:
        for sd in SEEDS:
            out.append(dict(family=fam, file=f, limit=lim, kind=kind, big=big, config="after", seed=sd))
            for cfg in ("loop", "mloop"):  # C53, step 2
                out.append(dict(family=fam, file=f, limit=lim, kind=kind, big=big, config=cfg, seed=sd))
        if lim == 3600:  # the references on seeds 1 and 2
            for sd in ("1", "2"):
                for cfg in ("base", "observe"):
                    out.append(dict(family=fam, file=f, limit=lim, kind=kind, big=big, config=cfg, seed=sd))
    return sorted(out, key=lambda j: -j["limit"])


def load():
    return list(csv.DictReader(open(OUT))) if OUT.exists() else []


def do_run(a):
    if a.detach:
        RAW.mkdir(parents=True, exist_ok=True)
        log = RAW / "run.log"
        p = subprocess.Popen([sys.executable, "-I", str(Path(__file__).resolve()), "run", "--jobs", str(a.jobs)]
                             + (["--after", str(a.after)] if a.after else []), stdout=open(log, "a"),
                             stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, start_new_session=True,
                             cwd=str(D.SOLVER))
        subprocess.Popen(["caffeinate", "-i", "-s", "-w", str(p.pid)], stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        (RAW / "run.pid").write_text(str(p.pid))
        print(f"started, pid {p.pid}, log {log}")
        return 0
    if a.after:
        print(f"waiting for pid {a.after} to end ({time.strftime('%H:%M:%S')})", flush=True)
        while True:
            try:
                os.kill(a.after, 0)
            except ProcessLookupError:
                break
            except PermissionError:
                pass
            time.sleep(30)
    done = {(r["file"], r["config"], r["seed"]) for r in load()}
    todo = [j for j in jobs() if (j["file"], j["config"], j["seed"]) not in done]
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    sha = D.sha(BIN)
    lock, big = threading.Lock(), threading.BoundedSemaphore(2)

    def one(j):
        started = time.strftime("%Y-%m-%d %H:%M:%S")
        tag = f"{stem(j['file'])}.{j['config']}" + ("" if j["seed"] == "d" else f".s{j['seed']}")
        path, tmp = R.materialize(j["file"], f"c52run_{tag}")
        flags = FLAGS[j["config"]] + ([] if j["seed"] == "d" else [f"-rnd-seed={j['seed']}"])
        try:
            row = R.run_one(BIN, path, flags, j["limit"], RAW / "out" / f"{tag}.txt")
        finally:
            if tmp:
                path.unlink(missing_ok=True)
        row.update(family=j["family"], file=j["file"], kind=j["kind"], config=j["config"], seed=j["seed"],
                   binary_sha=sha, limit=j["limit"], started=started, ended=time.strftime("%Y-%m-%d %H:%M:%S"))
        with lock:
            D.append(OUT, [row], FIELDS)
        print(f"  {j['family'][:22]:22s} {stem(j['file'])[:12]:12s} {j['config']:7s} seed {j['seed']} "
              f"{row.get('status', ''):8s} user {row.get('user')} ({time.strftime('%H:%M:%S')})", flush=True)

    def job(j):
        if j["big"]:
            with big:
                return one(j)
        return one(j)

    P.wait_for_load(4.0)
    print(f"{len(todo)} runs, {BIN.name} {sha}, {a.jobs} at a time ({time.strftime('%Y-%m-%d %H:%M:%S')})", flush=True)
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        list(ex.map(job, todo))
    print(f"ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return do_report(a)


def gmean(xs):
    return math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else None


def do_report(a):
    """Per instance and configuration the CPU times of the three seeds (an unsolved run counts at the limit, a bound
    marked >) and their geometric mean over MaxCDCL's. C53 (27 Nov): also the first loop (`loop`) and MaxCDCL with
    the loop's rules (`mloop`), and for the runs that print it the preprocessing's share (c prep, total)."""
    import json as _json
    import re as _re
    st = O.stored()
    new = defaultdict(dict)
    for r in load():
        new[(r["file"], r["seed"])][r["config"]] = r
    cols = [("base", "MaxCDCL"), ("old", "current place"), ("after", "new place"), ("loop", "loop"),
            ("mloop", "MaxCDCL + loop rules")]
    t_of = lambda r, lim: (float(r["user"]) if r["status"] == "ok" else float(lim))  # noqa: E731

    def prep_of(f, cfg, sd):
        tag = ("" if sd == "d" else f".s{sd}")
        p = RAW / "out" / f"{stem(f)}.{cfg}{tag}.txt"
        if not p.exists():
            return None
        m = _re.findall(r"^c prep (\{.*\})", p.read_text(errors="replace"), _re.M)
        return _json.loads(m[-1])["total"] if m else None

    print("CPU seconds per seed (default, 1, 2), the geometric mean over MaxCDCL's in brackets; an unsolved run counts "
          "at the limit (marked >). Below each loop cell: the preprocessing's seconds per seed.")
    print("| instance | kind | " + " | ".join(c[1] for c in cols) + " |")
    print("|---|---|" + "---|" * len(cols))
    for fam, f, lim, kind, _ in INSTANCES:
        vals, marks = {}, {}
        for key, _ in cols:
            vs, ms = [], []
            for sd in SEEDS:
                s, n = st.get((f, sd), {}), new.get((f, sd), {})
                r = {"base": n.get("base") or s.get("base"), "old": n.get("observe") or s.get("acdc"),
                     "after": n.get("after"), "loop": n.get("loop"), "mloop": n.get("mloop")}[key]
                if r:
                    vs.append(t_of(r, lim))
                    ms.append(("" if r["status"] == "ok" else ">") + f"{t_of(r, lim):.0f}")
                else:
                    ms.append("-")
            vals[key], marks[key] = vs, ms
        g = {k: gmean(v) if len(v) == 3 else None for k, v in vals.items()}
        cells = []
        for key, _ in cols:
            c = ", ".join(marks[key])
            if g[key] and g["base"] and key != "base":
                c += f" ({g[key] / g['base']:.2f})"
            elif g[key] and key == "base":
                c += f" (gm {g[key]:.0f})"
            if key in ("loop", "mloop"):
                pp = [prep_of(f, key, sd) for sd in SEEDS]
                if any(x is not None for x in pp):
                    c += " [prep " + ", ".join("-" if x is None else f"{x:.1f}" for x in pp) + "]"
            cells.append(c)
        print(f"| {fam} {stem(f)[:10]} | {kind} | " + " | ".join(cells) + " |")
    gm = {}
    for key, _ in cols:
        rs = []
        for fam, f, lim, kind, _ in INSTANCES:
            vb = [t_of(r, lim) for r in [(new.get((f, sd), {}).get("base") or st.get((f, sd), {}).get("base")) for sd in SEEDS] if r]
            vk = []
            for sd in SEEDS:
                s, n = st.get((f, sd), {}), new.get((f, sd), {})
                r = {"base": n.get("base") or s.get("base"), "old": n.get("observe") or s.get("acdc"),
                     "after": n.get("after"), "loop": n.get("loop"), "mloop": n.get("mloop")}[key]
                if r:
                    vk.append(t_of(r, lim))
            if len(vb) == 3 and len(vk) == 3:
                rs.append(gmean(vk) / gmean(vb))
        gm[key] = (gmean(rs), len(rs)) if rs else (None, 0)
    print("Over the instances, the geometric mean of each configuration's time over MaxCDCL's: " +
          ", ".join(f"{name} {gm[k][0]:.2f} ({gm[k][1]})" for k, name in cols if gm[k][0]))
    # C53, step 2 (27 Nov; the user: "we should clearly separate preprocessing and search in the paper"): each
    # configuration's time split into preprocessing and search. The preprocessing from tools/analysis/c53_prep.py
    # (stopped when the search starts, default seed; the runs before C53 do not print it), the search the geometric
    # mean of the three seeds' times less it (a bound when a seed is unsolved).
    pf = RES / "c53_prep.csv"
    prep = {}
    if pf.exists():
        for r in csv.DictReader(open(pf)):
            if r.get("prep"):
                prep[(r["file"], r["config"])] = _json.loads(r["prep"])["total"]
    pcfg = {"base": "base", "old": "current", "after": "after", "loop": "loop", "mloop": "mloop"}
    print()
    print("Preprocessing + search = total, CPU seconds (preprocessing measured once, stopped when the search starts; "
          "search = the geometric mean of the three seeds' totals less it; > a run unsolved at the limit):")
    print("| instance | " + " | ".join(c[1] for c in cols) + " |")
    print("|---|" + "---|" * len(cols))
    sums = {k: [0.0, 0.0, 0] for k, _ in cols}
    for fam, f, lim, kind, _ in INSTANCES:
        cells, full = [], True
        rowv = {}
        for key, _ in cols:
            vs, unsolved = [], False
            for sd in SEEDS:
                s, n = st.get((f, sd), {}), new.get((f, sd), {})
                r = {"base": n.get("base") or s.get("base"), "old": n.get("observe") or s.get("acdc"),
                     "after": n.get("after"), "loop": n.get("loop"), "mloop": n.get("mloop")}[key]
                if r:
                    vs.append(t_of(r, lim))
                    unsolved |= r["status"] != "ok"
            p = prep.get((f, pcfg[key]))
            if len(vs) == 3 and p is not None:
                tot = gmean(vs)
                rowv[key] = (p, tot)
                cells.append(f"{p:.1f} + {'>' if unsolved else ''}{max(tot - p, 0):.0f} = {tot:.0f}")
            else:
                full = False
                cells.append("-")
        if all(k in rowv for k, _ in cols):
            for k, (p, tot) in rowv.items():
                sums[k][0] += p
                sums[k][1] += tot
                sums[k][2] += 1
        print(f"| {fam} {stem(f)[:10]} | " + " | ".join(cells) + " |")
    if any(v[2] for v in sums.values()):
        print("| sum over the instances complete in every column | " + " | ".join(
            f"{v[0]:.0f} + {v[1] - v[0]:.0f} = {v[1]:.0f} ({v[2]})" if v[2] else "-" for v in sums.values()) + " |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("--jobs", type=int, default=6)
    r.add_argument("--after", type=int, default=0)
    r.add_argument("--detach", action="store_true")
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
