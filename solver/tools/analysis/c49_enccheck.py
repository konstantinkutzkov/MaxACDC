#!/usr/bin/env python3
"""C49, step 4 (23 Nov): the encoder check on the instances of C49's lists.

    python3 -I tools/analysis/c49_enccheck.py list [--max-mib 200]
    python3 -I tools/analysis/c49_enccheck.py run [--jobs 6] [--max-load 4] [--max-mib 200]
    python3 -I tools/analysis/c49_enccheck.py report

The user, 23 Nov: "OK, you can run the encoder on all 707 instances" (to the proposal to check all 707 instances of
C49's lists, not only the frontier's families: 591 of them were never run, and a crash or an encoder blowup is cheaper
to find in seconds per instance than during weeks of runs). The questions per instance: does the encoder run, does a
run crash, which constraints does the encoder write (the frontier is the open instances where it writes counting
constraints), how long does it take, and how much memory does the run need.

Runs: the release builds of C47's runs (the default unchanged; C47's switches stay off in C49, the user: "1. Yes"),
MaxACDC on the unweighted lists, WMaxACDC on the weighted ones, MaxACDC's default switches, seed 1. As in C35's encoder
check, 3 s of CPU, repeated with 30 and then 120 s when the encoder has not run (no summary, or 0 rounds). The
collection's files (<hash>.wcnf.xz, which the solvers do not read) are decompressed for each run into a temporary file,
deleted after it. Files with at most --max-mib MiB of text run, the largest first, up to --jobs at a time; the larger
ones (up to 6.5 GiB of text and 302 million clauses) need more memory than 6 runs at a time can share, and wait for
the user's go. A file listed in both tracks runs with both solvers.

Recorded per run (results/c49_enccheck.csv; outputs in results/raw/c49_enccheck/out/<kind>/<hash>.txt, not
committed): the outcome, exit code, CPU time, peak memory, the formula's size as the solver reports it (variables,
hard and soft clauses; BMO), and the encoder's summary.

report, per list and kind: the instances, those where the encoder ran, those where it wrote clauses and counting
constraints, crashes and other outcomes, the encoder's time and the peak memory (medians and largest); the frontier.
"""
import argparse
import csv
import json
import shutil
import statistics as st
import subprocess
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
LABEL = "c49_enccheck"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
LISTS = RES / "c49_lists.csv"
TMP = Path("/private/tmp/claude-501/-Users-konstantin-kutzkov-Desktop/d58b9551-3073-4746-9302-3291e9ec83bb/"
           "scratchpad/c49_enccheck_tmp")
SEED, LIMITS = 1, [3, 30, 120]
SIMP = {"maxacdc": D.SOLVER / "maxacdc" / "code" / "simp", "wmaxacdc": D.SOLVER / "wmaxacdc" / "code" / "simp"}
WANT = {"maxacdc": "3fa7877a05ad", "wmaxacdc": "9d500a33d81d"}  # the release builds of C47's runs
SOLVER_OF = {"unweighted": "maxacdc", "weighted": "wmaxacdc"}
FLAGS = E.DEFAULT
ENC_KEYS = ["rounds", "units", "one_clause", "counting", "form_plain", "form_seq", "form_gte", "cut", "clauses",
            "literals", "aux", "budget_kept", "budget_dropped", "gate_dropped", "ns_kept", "ns_dropped", "time"]
FIELDS = (["list", "group", "kind", "family", "hash", "file", "text_bytes", "solver", "binary_sha", "limit", "status",
           "exit_code", "user", "real", "rss", "conflicts", "vars", "hard", "soft", "bmo"] + ENC_KEYS
          + ["enc", "model_error"])


def lists():
    return list(csv.DictReader(open(LISTS)))


def text_sizes(rows):
    """file -> bytes of text: the file's size, or for a .xz file the uncompressed size from its index."""
    out, xzs = {}, []
    for r in rows:
        p = D.REPO / r["file"]
        if r["file"].endswith(".xz"):
            xzs.append(p)
        else:
            out[r["file"]] = p.stat().st_size
    for k in range(0, len(xzs), 200):
        res = subprocess.run(["xz", "--robot", "--list"] + [str(p) for p in xzs[k:k + 200]], capture_output=True,
                             text=True, check=True).stdout
        cur = None
        for ln in res.splitlines():
            t = ln.split("\t")
            if t[0] == "name":
                cur = t[1]
            elif t[0] == "file" and cur is not None:
                out[str(Path(cur).relative_to(D.REPO))] = int(t[4])
    return out


def jobs(max_mib):
    rows = lists()
    size = text_sizes(rows)
    out = [dict(r, text_bytes=size[r["file"]], solver=SOLVER_OF[r["kind"]]) for r in rows]
    small = [j for j in out if j["text_bytes"] <= max_mib * 2**20]
    large = [j for j in out if j["text_bytes"] > max_mib * 2**20]
    return sorted(small, key=lambda j: -j["text_bytes"]), large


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
    return {(r["kind"], r["hash"]): r for r in csv.DictReader(open(OUT_CSV))} if OUT_CSV.exists() else {}


def parse(text):
    row = {}
    js = None
    for ln in reversed(text.splitlines()):
        if ln.startswith("c acdc-encode {"):
            js = json.loads(ln[len("c acdc-encode "):])
            break
    row["enc"] = json.dumps(js, sort_keys=True) if js else ""
    for k in ENC_KEYS:
        row[k] = js.get(k, "") if js else ""
    small = E.parse(text)
    for k in ("vars", "hard", "soft", "bmo"):
        row[k] = small[k]
    return row, js


def task(bins, j):
    kind, h, solver = j["kind"], j["hash"], j["solver"]
    outdir = RAW / "out" / kind
    outdir.mkdir(parents=True, exist_ok=True)
    run_dir = RAW / "run" / f"{kind}_{h}"
    run_dir.mkdir(parents=True, exist_ok=True)
    src = D.REPO / j["file"]
    tmp = None
    row = {k: j.get(k, "") for k in ("list", "group", "kind", "family", "hash", "file", "text_bytes", "solver")}
    row["binary_sha"] = WANT[solver]
    try:
        if j["file"].endswith(".xz"):
            TMP.mkdir(parents=True, exist_ok=True)
            tmp = TMP / f"{kind}_{h}.wcnf"
            with open(tmp, "wb") as fh:
                subprocess.run(["xz", "-dc", str(src)], stdout=fh, check=True)
            path = str(tmp)
        else:
            path = j["file"]
        for limit in LIMITS:
            r = D.run_one(bins[solver], path, FLAGS, SEED, limit, run_dir)
            out = run_dir / D.raw_name(path, SEED)
            text = out.read_text(errors="replace")
            out.replace(outdir / f"{h}.txt")
            parsed, js = parse(text)
            row.update({k: r.get(k, "") for k in ("status", "exit_code", "user", "real", "rss", "conflicts",
                                                  "model_error")})
            row.update(parsed, limit=limit)
            if js is not None and js.get("rounds", 0) >= 1:
                break
    except Exception as e:  # recorded, so that one failing run does not stop the batch
        row.update(status=f"error {type(e).__name__}: {e}"[:200])
    finally:
        if tmp is not None and tmp.exists():
            tmp.unlink()
        shutil.rmtree(run_dir, ignore_errors=True)
    return row


def do_list(a):
    small, large = jobs(a.max_mib)
    print(f"{len(small)} runs with at most {a.max_mib} MiB of text, {len(large)} larger:")
    for j in sorted(large, key=lambda j: -j["text_bytes"]):
        print(f"  {j['text_bytes'] / 2**20:7.0f} MiB  {int(j['hard'] or 0) + int(j['soft'] or 0):>12,} clauses  "
              f"{j['list']:8s} {j['kind']:10s} {j['family']}")
    return 0


def do_run(a):
    bins = frozen()
    small, large = jobs(a.max_mib)
    D.check_label(RAW, dict(binaries=WANT, flags=FLAGS, seed=SEED, limits=LIMITS, lists=D.sha(LISTS)))
    done = load()
    todo = [j for j in small if (j["kind"], j["hash"]) not in done]
    print(f"{len(todo)} runs of at most {a.max_mib} MiB of text ({len(large)} larger wait), limits {LIMITS} s, "
          f"up to {a.jobs} at a time ({time.strftime('%Y-%m-%d %H:%M:%S')})", flush=True)
    P.wait_for_load(a.max_load)
    k = [0]

    def cb(row):
        k[0] += 1
        D.append(OUT_CSV, [row], FIELDS)
        if k[0] % 25 == 0 or row["status"] not in ("ok", "timeout") or row.get("rounds") in ("", 0, "0"):
            print(f"  {k[0]}/{len(todo)} {row['list']:8s} {row['kind']:10s} {row['family'][:24]:24s} {row['status']:8s} "
                  f"limit {row.get('limit', '')}, rounds {row.get('rounds', '')}, counting {row.get('counting', '')}, "
                  f"{int(row.get('rss') or 0) / 2**20:6.0f} MiB ({time.strftime('%H:%M:%S')})", flush=True)

    C46.pool(todo, lambda j: task(bins, j), a.jobs, cb)
    print(f"run ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


def do_report(a):
    rows = list(load().values())
    print(f"{len(rows)} runs\n")
    print("| list | kind | instances | encoder ran | wrote clauses | counting constraints | crashes, other | "
          "encoder s: median, largest | peak MiB: median, largest |")
    print("|---|---|---:|---:|---:|---:|---|---|---|")
    for lst in ("solved", "frontier", "control"):
        for kind in ("unweighted", "weighted"):
            rs = [r for r in rows if r["list"] == lst and r["kind"] == kind]
            if not rs:
                continue
            ran = [r for r in rs if r["rounds"] not in ("", "0")]
            wrote = [r for r in ran if int(float(r["clauses"] or 0)) > 0]
            cnt = [r for r in ran if int(float(r["counting"] or 0)) > 0]
            bad = [r for r in rs if r["status"] not in ("ok", "timeout")]
            et = [float(r["time"]) for r in ran if r["time"] != ""]
            mem = [int(r["rss"]) / 2**20 for r in rs if r["rss"]]
            print(f"| {lst} | {kind} | {len(rs)} | {len(ran)} | {len(wrote)} | {len(cnt)} | {len(bad)} | "
                  f"{st.median(et) if et else float('nan'):.2f}, {max(et) if et else float('nan'):.2f} | "
                  f"{st.median(mem) if mem else float('nan'):.0f}, {max(mem) if mem else float('nan'):.0f} |")
    for r in rows:
        if r["status"] not in ("ok", "timeout") or r["rounds"] in ("", "0"):
            print(f"  {r['list']} {r['kind']} {r['family']} {r['hash']}: {r['status']} (exit {r['exit_code']}), limit "
                  f"{r['limit']}, rounds {r['rounds'] or '-'} {r.get('model_error', '')}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    li = sub.add_parser("list")
    li.add_argument("--max-mib", type=int, default=200)
    r = sub.add_parser("run")
    r.add_argument("--jobs", type=int, default=6)
    r.add_argument("--max-load", type=float, default=4.0)
    r.add_argument("--max-mib", type=int, default=200)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"list": do_list, "run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
