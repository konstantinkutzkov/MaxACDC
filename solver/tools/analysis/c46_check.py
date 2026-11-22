#!/usr/bin/env python3
"""C46 (22 Nov): the encoders' memory fix, checked: the same clauses, and how much memory it saves.

    python3 -I tools/analysis/c46_check.py identity [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c46_check.py memory [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c46_check.py report

The user, 22 Nov: "The memory issue the audit found is important, we should strive for a memory efficient solver. A
small increase over MaxCDCL's memory is acceptable but not this 5 to 10 times memory usage increase. This is very
important and we should always check the memory usage from now." C46 stores each long term of a constraint as the index
of its soft clause instead of a copy (both encoders, core/AcdcEncode.cc), moves the constraint lists instead of
copying them, and returns 0 at once from encSelect's degree key when no hard clause has 2 or 3 literals (every degree
is 0 then). Nothing else changes, so the encoders must write the same clauses in the same order.

identity: every file of C35's encoder check (tools/analysis/c35_enccheck.py: set-covering and kbtree with MaxACDC; mpe,
qcp, drmx-atmostk and drmx-cryptogen with WMaxACDC; 560 files), run by the debug binaries before C46 (MaxACDC
f34dd45b7d08, WMaxACDC 4d83a77b704d) and after (MaxACDC 0c5f43dbfc80, WMaxACDC b4bb86229911) with MaxACDC's default
switches and -acdc-encode-dump, which prints the formula the constraints are computed from, each constraint, and every
clause the encoder writes. Seed 1, 3 s; the two outputs' encoder lines (`c acdc-enc ...`, and the summary
`c acdc-encode {...}` without its time and the counters that change during the search, SEARCH_KEYS) must agree line
for line. When they differ and one is a prefix of the other,
or a summary is missing, the CPU limit stopped an encoder: both run again with 30 s, then 120 s.

memory: the release binaries (MaxACDC 4eca837ae693 before, abaffad4eac4 after; WMaxACDC de89587f3d97 before,
dd94a748f925 after) on all 55 set-covering files and the two largest files of each other family of the encoder check:
the baseline (the binary after C46 without switches, the code path of MaxCDCL or WMaxCDCL), and the default switches
before and after C46. Seed 1, 20 s (the encoder runs within the first seconds; the baseline's memory grows with its
search, so all three run equally long). Peak memory from /usr/bin/time -l.

report: identity: per family, the files compared, identical, different (with the first difference), still incomplete.
memory: per file, peak MiB of the baseline, before and after, the ratios to the baseline, and the encoder's time before
and after; per family the median and largest ratios.
Rows go to results/c46_identity.csv and results/c46_memory.csv, outputs to results/raw/c46_check/ (not committed).
"""
import argparse
import csv
import json
import re
import shutil
import statistics as st
import sys
import time
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c35_enccheck as E  # noqa: E402

RES = D.RES
LABEL = "c46_check"
RAW = RES / "raw" / LABEL
ID_CSV = RES / "c46_identity.csv"
MEM_CSV = RES / "c46_memory.csv"
SCRATCH = Path("/private/tmp/claude-501/-Users-konstantin-kutzkov-Desktop/d58b9551-3073-4746-9302-3291e9ec83bb/"
               "scratchpad/c46_pre")
SIMP = {"maxacdc": D.SOLVER / "maxacdc" / "code" / "simp", "wmaxacdc": D.SOLVER / "wmaxacdc" / "code" / "simp"}
BINARIES = {  # name -> (source, checksum)
    "maxacdc_debug_pre": (SCRATCH / "maxacdc_debug_f34dd45b7d08", "f34dd45b7d08"),
    "maxacdc_debug_c46": (SIMP["maxacdc"] / "maxacdc", "0c5f43dbfc80"),
    "wmaxacdc_debug_pre": (SCRATCH / "wmaxacdc_debug_4d83a77b704d", "4d83a77b704d"),
    "wmaxacdc_debug_c46": (SIMP["wmaxacdc"] / "wmaxacdc", "b4bb86229911"),
    "maxacdc_release_pre": (SCRATCH / "maxacdc_release_4eca837ae693", "4eca837ae693"),
    "maxacdc_release_c46": (SIMP["maxacdc"] / "maxacdc_release", "abaffad4eac4"),
    "wmaxacdc_release_pre": (SCRATCH / "wmaxacdc_release_de89587f3d97", "de89587f3d97"),
    "wmaxacdc_release_c46": (SIMP["wmaxacdc"] / "wmaxacdc_release", "dd94a748f925"),
}
DEFAULT = E.DEFAULT
SEED = 1
ID_LIMITS = [3, 30, 120]
MEM_LIMIT = 20
ID_FIELDS = ["family", "file", "solver", "limit", "result", "lines", "clauses", "first_difference"]
MEM_FIELDS = D.FIELDS + ["solver", "run", "file", "lb_trace", "enc"]
MEM_RUNS = {  # run -> (binary build tag, flags)
    "base": ("c46", []),
    "pre": ("pre", DEFAULT),
    "c46": ("c46", DEFAULT),
}


def frozen():
    out = {}
    for name, (src, want) in BINARIES.items():
        dst = RAW / name
        dst.parent.mkdir(parents=True, exist_ok=True)
        if not dst.exists():
            shutil.copy2(src, dst)
        if D.sha(dst) != want:
            sys.exit(f"{dst} is {D.sha(dst)}, not {want}")
        out[name] = dst
    return out


def all_files():
    return [(fam, f, E.FAMILIES[fam][1]) for fam in E.FAMILIES for f in E.files(fam)]


def load(path, key):
    return {key(r): r for r in csv.DictReader(open(path))} if path.exists() else {}


# the summary's counters that change during the search (subsumption and elimination skipping our clauses, the
# conflicts and decisions of the constraints) and its time: a run stopped by the CPU limit stops at another point
SEARCH_KEYS = ("time", "sbsm_skipped", "elim_skipped", "comp_decisions", "comp_conflicts", "comp_missed")


def enc_lines(text):
    """The encoder's lines: the dump (c acdc-enc ...) and the summary without the counters of the search (SEARCH_KEYS);
    None if there is no summary."""
    out, summary = [], None
    for ln in text.splitlines():
        if ln.startswith("c acdc-encode {"):
            j = json.loads(ln[len("c acdc-encode "):])
            for k in SEARCH_KEYS:
                j.pop(k, None)
            summary = "c acdc-encode " + json.dumps(j, sort_keys=True)
        elif ln.startswith("c acdc-enc "):
            out.append(ln)
    if summary is None:
        return None
    return out + [summary]


def identity_one(bins, fam, f, solver):
    outdir = RAW / "identity" / fam
    outdir.mkdir(parents=True, exist_ok=True)
    name = Path(f).name
    result = {"family": fam, "file": f, "solver": solver}
    for limit in ID_LIMITS:
        texts = {}
        for tag in ("pre", "c46"):  # one after the other, so the two runs of a file never share run_one's file name
            path = outdir / f"{name}.{tag}.txt"
            D.run_one(bins[f"{solver}_debug_{tag}"], f, DEFAULT + ["-acdc-encode-dump"], SEED, limit, outdir)
            (outdir / D.raw_name(f, SEED)).replace(path)
            texts[tag] = enc_lines(path.read_text(errors="replace"))
        a, b = texts["pre"], texts["c46"]
        result["limit"] = limit
        if a is not None and b is not None and a == b:
            result.update(result="identical", lines=len(a), first_difference="",
                          clauses=sum(1 for x in a if x.startswith("c acdc-enc clause")))
            return result
        prefix = a is None or b is None or a[:len(b)] == b or b[:len(a)] == a
        if a is not None and b is not None and not prefix:
            i = next(i for i, (p, q) in enumerate(zip(a, b)) if p != q)
            result.update(result="different", lines=max(len(a), len(b)), clauses="",
                          first_difference=f"line {i}: {a[i][:150]} / {b[i][:150]}")
            return result
    result.update(result="incomplete", lines="", clauses="", first_difference="a CPU limit stopped an encoder")
    return result


def pool(jobs, task, n, done_cb):
    with ThreadPoolExecutor(max_workers=n) as ex:
        running, queue = {}, list(jobs)
        while queue or running:
            while queue and len(running) < n:
                j = queue.pop(0)
                running[ex.submit(task, j)] = j
            finished, _ = wait(running, return_when=FIRST_COMPLETED)
            for fut in finished:
                running.pop(fut)
                done_cb(fut.result())


def do_identity(a):
    bins = frozen()
    D.check_label(RAW, dict(binaries={n: b[1] for n, b in BINARIES.items()}, seed=SEED, flags=DEFAULT,
                            id_limits=ID_LIMITS, mem_limit=MEM_LIMIT, families={k: list(v) for k, v in E.FAMILIES.items()}))
    done = load(ID_CSV, lambda r: r["file"])
    jobs = [j for j in all_files() if j[1] not in done]
    print(f"identity: {len(jobs)} files, up to {a.jobs} at a time ({time.strftime('%H:%M:%S')})", flush=True)
    P.wait_for_load(a.max_load)
    k = [0]

    def cb(row):
        k[0] += 1
        D.append(ID_CSV, [row], ID_FIELDS)
        if row["result"] != "identical" or k[0] % 50 == 0:
            print(f"  {k[0]}/{len(jobs)} {row['family']:18s} {Path(row['file']).name[:40]:40s} {row['result']} "
                  f"(limit {row['limit']}) {row['first_difference'][:120]} ({time.strftime('%H:%M:%S')})", flush=True)

    pool(jobs, lambda j: identity_one(bins, *j), a.jobs, cb)
    print(f"identity ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


def mem_files():
    out = []
    for fam in E.FAMILIES:
        fs = E.files(fam)
        if fam == "set-covering":
            out += [(fam, f, E.FAMILIES[fam][1]) for f in fs]
        else:
            big = sorted(fs, key=lambda f: (D.REPO / f).stat().st_size, reverse=True)[:2]
            out += [(fam, f, E.FAMILIES[fam][1]) for f in big]
    return out


def do_memory(a):
    bins = frozen()
    D.check_label(RAW, dict(binaries={n: b[1] for n, b in BINARIES.items()}, seed=SEED, flags=DEFAULT,
                            id_limits=ID_LIMITS, mem_limit=MEM_LIMIT, families={k: list(v) for k, v in E.FAMILIES.items()}))
    done = load(MEM_CSV, lambda r: (r["file"], r["run"]))
    jobs = [(fam, f, solver, run) for fam, f, solver in mem_files() for run in MEM_RUNS if (f, run) not in done]
    print(f"memory: {len(jobs)} runs, up to {a.jobs} at a time ({time.strftime('%H:%M:%S')})", flush=True)
    P.wait_for_load(a.max_load)
    cm = D.commit()

    def task(j):
        fam, f, solver, run = j
        tag, flags = MEM_RUNS[run]
        outdir = RAW / "memory" / run
        outdir.mkdir(parents=True, exist_ok=True)
        name = f"{solver}_release_{tag}"
        row = D.run_one(bins[name], f, flags, SEED, MEM_LIMIT, outdir)
        row.update(group=LABEL, family=fam, instance=Path(f).name, config=run, seed=SEED, limit=MEM_LIMIT,
                   binary_sha=BINARIES[name][1], commit=cm, solver=solver, run=run, file=f)
        return row

    k = [0]

    def cb(row):
        k[0] += 1
        D.append(MEM_CSV, [row], MEM_FIELDS)
        print(f"  {k[0]}/{len(jobs)} {row['family']:18s} {row['instance'][:36]:36s} {row['run']:4s} {row['status']:8s} "
              f"{float(row['user'] or 0):5.1f} s, {int(row['rss'] or 0) / 2**20:7.0f} MiB ({time.strftime('%H:%M:%S')})",
              flush=True)

    pool(jobs, task, a.jobs, cb)
    print(f"memory ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


def enc_time(r):
    try:
        return json.loads(r["enc"]).get("time", float("nan")) if r.get("enc") else float("nan")
    except ValueError:
        return float("nan")


def do_report(a):
    ids = load(ID_CSV, lambda r: r["file"])
    if ids:
        print("identity (encoder lines before and after C46):")
        print("| family | files | identical | different | incomplete | clauses written (median, largest) |")
        print("|---|---:|---:|---:|---:|---|")
        for fam in E.FAMILIES:
            rs = [r for r in ids.values() if r["family"] == fam]
            if not rs:
                continue
            cl = [int(r["clauses"]) for r in rs if r["result"] == "identical"]
            print(f"| {fam} | {len(rs)} | {sum(r['result'] == 'identical' for r in rs)} | "
                  f"{sum(r['result'] == 'different' for r in rs)} | {sum(r['result'] == 'incomplete' for r in rs)} | "
                  f"{st.median(cl) if cl else '-'}, {max(cl) if cl else '-'} |")
        for r in ids.values():
            if r["result"] != "identical":
                print(f"  {r['result']}: {r['file']} {r['first_difference']}")
    mem = load(MEM_CSV, lambda r: (r["file"], r["run"]))
    if mem:
        print("\nmemory (release builds, 20 s, peak MiB):")
        print("| family | file | baseline | before C46 | after C46 | before / baseline | after / baseline | "
              "encoder s: before / after |")
        print("|---|---|---:|---:|---:|---:|---:|---|")
        per = {}
        for fam, f, solver in mem_files():
            b, x, y = mem.get((f, "base")), mem.get((f, "pre")), mem.get((f, "c46"))
            if not (b and x and y):
                continue
            mb, mx, my = (int(r["rss"]) / 2**20 for r in (b, x, y))
            per.setdefault(fam, []).append((mx / mb, my / mb))
            print(f"| {fam} | {Path(f).name} | {mb:.0f} | {mx:.0f} | {my:.0f} | {mx / mb:.2f} | {my / mb:.2f} | "
                  f"{enc_time(x):.2f} / {enc_time(y):.2f} |")
        print()
        for fam, v in per.items():
            print(f"{fam}: before / baseline median {st.median(p for p, _ in v):.2f}, largest {max(p for p, _ in v):.2f}; "
                  f"after / baseline median {st.median(q for _, q in v):.2f}, largest {max(q for _, q in v):.2f} "
                  f"({len(v)} files)")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    for c in ("identity", "memory"):
        p = sub.add_parser(c)
        p.add_argument("--jobs", type=int, default=6)
        p.add_argument("--max-load", type=float, default=4.0)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"identity": do_identity, "memory": do_memory, "report": do_report}.get(
        a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
