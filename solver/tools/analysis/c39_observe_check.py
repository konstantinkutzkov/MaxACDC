#!/usr/bin/env python3
"""C39 part 2 (25 Nov): the checks of the drop rule's observe mode (notes/c39_drop_design.md, checks 1 and 2).

    python3 -I tools/analysis/c39_observe_check.py run [--jobs 6]
    python3 -I tools/analysis/c39_observe_check.py report

The user, 25 Nov: "Yes, build the observe mode and its checks". The release build under test
(maxacdc/code/simp/maxacdc_release) against the frozen release build of C49's runs (c49_runs.frozen(), the code
before this change, commit 000fc8c):
  1. without the new switch, the same search: `base` (no switches) on 4 instances and `acdc` (the default switches)
     on 8; status, conflicts, decisions, propagations, the three tick counters, the lookahead calls and the optimum
     equal; the new code's cost in instructions (/usr/bin/time -l);
  1b. the counters' file of -acdc-use the same, byte for byte, on 3 instances (a clause's number now comes from a
     sorted list of our clauses instead of an array over the whole clause arena);
  2. with -acdc-drop-observe, the same search as `acdc` with the new build on the 8; its cost in instructions and in
     peak memory; its c acdc-drop lines, whose clock (MaxCDCL's ticks) per CPU second sets the default of
     -acdc-drop-first (26 Nov: the first build counted clause reads and the counters' records; the rows of the
     new build were run again after the change, the frozen build's kept).
The instances, each run to its end (all solved within 4 minutes in stored runs): C49's identity set
(c49_runs.IDENTITY_SET: three spin glasses, iam-privilege-escalation-repair, overcommitted-scheduling) and three of
the seed check: circuit-debugging (772,183 variables, 2.9 GiB, the largest clause arena), maximum-common-subgraph and
max-clique. Rows in results/c39_observe_check.csv; outputs in results/raw/c39_observe/out/ (not committed).
"""
import argparse
import csv
import filecmp
import json
import re
import statistics as st
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c35_enccheck as E  # noqa: E402
import c49_runs as R  # noqa: E402

RES = D.RES
OUT = RES / "c39_observe_check.csv"
RAW = RES / "raw" / "c39_observe"
NEW = D.SOLVER / "maxacdc" / "code" / "simp" / "maxacdc_release"
LIMIT = 600
SEED_CHECK = [  # three of the seed check (results/c49_trialtest2.csv)
    ("circuit-debugging", "data/mse/collection/files/a2bc02ec50e92e85b7218f2afe7fd2b7.wcnf.xz"),
    ("maximum-common-subgraph", "data/mse/collection/files/d0e36309a04879a7bddb1ff6095c20a3.wcnf.xz"),
    ("max-clique", "data/mse/collection/files/dbe0d8f8796f69f5ea88d375eaeb02f9.wcnf.xz"),
]
SAME = ["status", "conflicts", "decisions", "propagations", "ticks", "lk_ticks", "s_ticks", "lookaheads", "optimum"]
FIELDS = ["what", "name", "file", "config", "binary", "binary_sha", "status", "exit_code", "user", "real", "rss",
          "instructions"] + SAME[1:] + ["drop_lines", "drop_end", "started", "ended"]


def instances():
    return [(w, f) for w, f in R.IDENTITY_SET] + list(SEED_CHECK)


BASE4 = ("spinglass5_9", "dbe7edc989e4923d69964b0009b18eaa", "d0e36309a04879a7bddb1ff6095c20a3",
         "a2bc02ec50e92e85b7218f2afe7fd2b7")  # spinglass5_9, overcommitted, maximum-common-subgraph, circuit-debugging
USE3 = ("spinglass5_9", "dbe7edc989e4923d69964b0009b18eaa", "a2bc02ec50e92e85b7218f2afe7fd2b7")


def plan():
    inst = instances()
    names = {f: Path(f).name.split(".")[0] for _, f in inst}
    base4 = {f for _, f in inst if names[f] in BASE4}
    use3 = {f for _, f in inst if names[f] in USE3}
    jobs = []
    for what, f in inst:
        if f in base4:
            jobs += [(what, f, names[f], "base", b) for b in ("frozen", "new")]
        jobs += [(what, f, names[f], "acdc", b) for b in ("frozen", "new")]
        if f in use3:
            jobs += [(what, f, names[f], "use", b) for b in ("frozen", "new")]
        jobs.append((what, f, names[f], "observe", "new"))
    return jobs


def flags(cfg, outdir, name, binary):
    if cfg == "base":
        return []
    if cfg == "acdc":
        return list(E.DEFAULT)
    if cfg == "use":
        return list(E.DEFAULT) + [f"-acdc-use={outdir / f'{name}.{binary}.use'}"]
    return list(E.DEFAULT) + ["-acdc-drop-observe"]


def load():
    return list(csv.DictReader(open(OUT))) if OUT.exists() else []


def do_run(a):
    bins = {"frozen": R.frozen()["unweighted"], "new": NEW}
    outdir = RAW / "out"
    outdir.mkdir(parents=True, exist_ok=True)
    done = {(r["file"], r["config"], r["binary"]) for r in load()}
    todo = [j for j in plan() if (j[1], j[3], j[4]) not in done]
    print(f"{len(todo)} runs; frozen {bins['frozen'].name}, new {D.sha(NEW)} ({time.strftime('%H:%M:%S')})", flush=True)

    def job(j):
        what, f, name, cfg, b = j
        started = time.strftime("%Y-%m-%d %H:%M:%S")
        outfile = outdir / f"{name}.{cfg}.{b}.txt"
        path, tmp = R.materialize(f, f"c39obs_{name}_{cfg}_{b}")
        try:
            row = R.run_one(bins[b], path, flags(cfg, outdir, name, b), LIMIT, outfile)
        finally:
            if tmp:
                path.unlink(missing_ok=True)
        text = outfile.read_text(errors="replace")
        lines = re.findall(r"^c acdc-drop (\{.*\})", text, re.M)
        end = re.findall(r"^c acdc-drop-end (\{.*\})", text, re.M)
        row.update(what=what, name=name, file=f, config=cfg, binary=b, binary_sha=D.sha(bins[b]),
                   drop_lines=len(lines), drop_end=end[-1] if end else "", started=started,
                   ended=time.strftime("%Y-%m-%d %H:%M:%S"))
        D.append(OUT, [row], FIELDS)
        print(f"  {name[:16]:16s} {cfg:7s} {b:6s} {row.get('status', ''):8s} user {row.get('user')} "
              f"conflicts {row.get('conflicts')} ({time.strftime('%H:%M:%S')})", flush=True)

    P.wait_for_load(a.max_load)
    # circuit-debugging's runs (2.4 to 3 GiB each) spread over the batch: at most two of them at a time
    big = [j for j in todo if j[2] == "a2bc02ec50e92e85b7218f2afe7fd2b7"]
    rest = [j for j in todo if j[2] != "a2bc02ec50e92e85b7218f2afe7fd2b7"]
    todo = []
    while big or rest:
        todo += big[:2] + rest[:4]
        big, rest = big[2:], rest[4:]
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        list(ex.map(job, todo))
    return do_report(a)


def ratio(x, y):
    try:
        return float(x) / float(y)
    except (TypeError, ValueError, ZeroDivisionError):
        return None


def do_report(a):
    rows = load()
    by = {(r["file"], r["config"], r["binary"]): r for r in rows}
    ok = True
    print("check 1: the same search without the new switch (frozen build against the new one)")
    for cfg in ("base", "acdc", "use"):
        for what, f in instances():
            x, y = by.get((f, cfg, "frozen")), by.get((f, cfg, "new"))
            if not (x and y):
                continue
            same = all(str(x.get(k)) == str(y.get(k)) for k in SAME)
            extra = ""
            if cfg == "use":
                name = x["name"]
                u1, u2 = RAW / "out" / f"{name}.frozen.use", RAW / "out" / f"{name}.new.use"
                same_file = u1.exists() and u2.exists() and filecmp.cmp(u1, u2, shallow=False)
                extra = f", counters' file {'the same' if same_file else 'DIFFERENT'}"
                same = same and same_file
            ok &= same and x["status"] == "ok"
            print(f"  {cfg:5s} {x['name'][:28]:28s} {'same' if same else 'DIFFERENT'}: conflicts {x['conflicts']} / "
                  f"{y['conflicts']}, instructions new/frozen {ratio(y['instructions'], x['instructions']) or 0:.4f}, "
                  f"peak memory new/frozen {ratio(y['rss'], x['rss']) or 0:.3f}{extra}")
    print("check 2: the observe mode against `acdc`, both with the new build")
    speeds = []
    for what, f in instances():
        x, y = by.get((f, "acdc", "new")), by.get((f, "observe", "new"))
        if not (x and y):
            continue
        same = all(str(x.get(k)) == str(y.get(k)) for k in SAME)
        ok &= same and x["status"] == "ok"
        end = json.loads(y["drop_end"]) if y["drop_end"] else {}
        user = float(y["user"] or 0)
        speed = end.get("clock", 0) / user if user else 0
        speeds.append(speed)
        print(f"  {y['name'][:28]:28s} {'same' if same else 'DIFFERENT'}: conflicts {x['conflicts']} / {y['conflicts']}, "
              f"instructions {ratio(y['instructions'], x['instructions']) or 0:.4f}, peak memory "
              f"{ratio(y['rss'], x['rss']) or 0:.3f}, checks {y['drop_lines']}, ticks per CPU second "
              f"{speed / 1e6:.1f} million, our clause reads {ratio(end.get('our_reads'), end.get('reads')) or 0:.3f}, "
              f"conflicts with ours {ratio(end.get('conflicts_ours'), end.get('conflicts')) or 0:.3f} "
              f"(with a guard {ratio(end.get('conflicts_guard'), end.get('conflicts')) or 0:.3f}), "
              f"forced original literals ours {ratio(end.get('forced_ours'), end.get('forced')) or 0:.3f}")
    if speeds:
        print(f"the clock, ticks per CPU second: median {st.median(speeds) / 1e6:.1f} million (from "
              f"{min(speeds) / 1e6:.1f} to {max(speeds) / 1e6:.1f}); a first check at about 60 s: "
              f"{60 * st.median(speeds):.3g} ticks")
    print("all checks passed" if ok else "a check FAILED")
    return 0 if ok else 1


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("--jobs", type=int, default=6)
    r.add_argument("--max-load", type=float, default=4.0)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
