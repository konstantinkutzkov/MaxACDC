#!/usr/bin/env python3
"""C49 (24 Nov): the paper's runs, group by group, in batches of at most 7.5 hours.

    python3 -I tools/analysis/c49_runs.py plan --group frontier        # writes the group's batches, no runs
    python3 -I tools/analysis/c49_runs.py run --batch F1 [--detach]    # one batch, both solvers
    python3 -I tools/analysis/c49_runs.py report [--batch F1]

The decisions (PLAN.md, C49, 24 Nov), the user: "Option A, schedule by file size"; "OK, use 1 hour limit, and we will
run hard instances with a 3 hour limit during weekends"; the laptop free for "About 7-8 hours at once"; "Yes, run the
baseline fresh everywhere with the very same seeds as the MaxACDC".
  - Instances: C49's lists (results/c49_lists.csv; tools/analysis/c49_lists.py), by group: the frontier (batches F1,
    F2, ...), the controls (C...), the solved sample's 20-minute pass (S...).
  - Solvers: on unweighted instances MaxACDC's release build without switches (MaxCDCL's search, `base`) and with the
    default switches (`acdc`, c35_enccheck.DEFAULT); on weighted ones WMaxACDC's the same way. The binaries are frozen
    by checksum in results/raw/c49_runs/bin/ at the first run. Both run with (W)MaxCDCL's default seed, no -rnd-seed
    (the user, 24 Nov: "Yes, use the default seed for both"; the seed feeds only the random choice of the conflicts
    after which the lookahead runs).
  - Limits: 1 hour of CPU time per run (the solved sample's first pass: 20 minutes).
  - Scheduling by the file's text size: up to 200 MiB 6 runs at a time, up to 1 GiB 3, larger ones alone; a guard stops
    a run whose processes pass GUARD_MIB (recorded as "memory guard"). The two runs of an instance start together.
  - Batches: a group's instances in the order unweighted then weighted, family by family and the larger files first,
    packed while the batch's time, counting every run at its limit, stays within 7.5 hours. The plan is written before
    any run (results/c49_batches.csv) and not changed by the results.
  - Recorded per run (results/c49_runs.csv): the status, CPU and wall time, the best cost and the lower bound with their
    traces (each o and LB line stamped with its wall-clock second), the peak memory, the conflicts, the model checked
    against the formula (c19_dev.check_model), the encoder's summary line, the binary's checksum. A batch can be started
    again: the runs already recorded are kept.
"""
import argparse
import csv
import os
import re
import shutil
import signal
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
import c35_enccheck as E  # noqa: E402
import c49_enccheck as B  # noqa: E402

RES = D.RES
RAW = RES / "raw" / "c49_runs"
BATCHES = RES / "c49_batches.csv"
OUT = RES / "c49_runs.csv"
TMP = B.TMP.parent / "c49_runs_tmp"
SRC = {"unweighted": D.SOLVER / "maxacdc" / "code" / "simp" / "maxacdc_release",
       "weighted": D.SOLVER / "wmaxacdc" / "code" / "simp" / "wmaxacdc_release"}
CONFIGS = {"base": [], "acdc": E.DEFAULT}
SEED_FLAGS = []  # (W)MaxCDCL's default seed (91648253): no -rnd-seed for either solver
LIMIT = {"frontier": 3600, "control": 3600, "solved": 1200}
PREFIX = {"frontier": "F", "control": "C", "solved": "S"}
LANES = [("small", 200 * 2**20, 6), ("medium", 2**30, 3), ("large", None, 1)]
BATCH_HOURS = 7.5
GUARD_MIB = 28000
BFIELDS = ["batch", "group", "kind", "family", "hash", "file", "text_bytes", "lane", "limit"]
FIELDS = ["batch", "group", "kind", "family", "hash", "config", "binary_sha", "limit", "status", "exit_code", "user",
          "real", "rss", "conflicts", "best", "lb", "optimum", "best_known", "o_trace", "lb_trace", "model_error",
          "guard", "enc", "started", "ended"]


def lane_of(text_bytes):
    for name, top, _ in LANES:
        if top is None or text_bytes <= top:
            return name
    return "large"


def par_of(lane):
    return {n: p for n, _, p in LANES}[lane]


# --- the plan ---------------------------------------------------------------------------------------------------------

def do_plan(a):
    small, large = B.jobs(10**9)
    lists = {(r["kind"], r["hash"]): r for r in csv.DictReader(open(RES / "c49_lists.csv"))}
    rows = [j for j in small + large if j["list"] == a.group]
    rows.sort(key=lambda j: (j["kind"] != "unweighted", j["family"], -j["text_bytes"]))
    limit = LIMIT[a.group]
    batches, cur, hours = [], [], defaultdict(float)

    def wall(h):
        return sum(h[n] / par_of(n) for n in h)

    for j in rows:
        lane = lane_of(j["text_bytes"])
        h = dict(hours)
        h[lane] = h.get(lane, 0) + 2 * limit / 3600
        if cur and wall(h) > BATCH_HOURS:
            batches.append(cur)
            cur, hours = [], defaultdict(float)
            h = {lane: 2 * limit / 3600}
        cur.append(dict(j, lane=lane))
        hours = defaultdict(float, h)
    if cur:
        batches.append(cur)
    old = [r for r in csv.DictReader(open(BATCHES))] if BATCHES.exists() else []
    if any(r["group"] == a.group for r in old):
        sys.exit(f"{BATCHES} already has the group {a.group}: the plan is not changed once written")
    out = list(old)
    for i, b in enumerate(batches, 1):
        for j in b:
            out.append(dict(batch=f"{PREFIX[a.group]}{i}", group=a.group, kind=j["kind"], family=j["family"],
                            hash=j["hash"], file=j["file"], text_bytes=j["text_bytes"], lane=j["lane"], limit=limit))
    with open(BATCHES, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=BFIELDS)
        w.writeheader()
        w.writerows(out)
    for i, b in enumerate(batches, 1):
        h = defaultdict(float)
        for j in b:
            h[j["lane"]] += 2 * limit / 3600
        fams = Counter(f"{j['family']} ({j['kind'][:3]})" for j in b)
        print(f"{PREFIX[a.group]}{i}: {len(b)} instances, at most {wall(h):.1f} h; " +
              ", ".join(f"{f} {n}" for f, n in fams.items()))
    print(f"{len(batches)} batches written to {BATCHES}")
    return 0


# --- one run ----------------------------------------------------------------------------------------------------------

def group_rss_mib(pgid):
    out = subprocess.run(["ps", "-ax", "-o", "pgid=,rss="], capture_output=True, text=True).stdout
    return sum(int(r) for g, r in (ln.split() for ln in out.splitlines() if ln.strip()) if int(g) == pgid) / 1024.0


def run_one(binary, path, flags, limit, outfile):
    """c19_dev.run_one with a memory guard: the o and LB lines stamped, the model checked, the summary kept."""
    cmd = ["/usr/bin/time", "-l", str(binary)] + flags + SEED_FLAGS + [f"-cpu-lim={limit}", str(path)]
    t0 = time.monotonic()
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace",
                            bufsize=1, start_new_session=True)
    err, hit, done = [], [], threading.Event()
    threading.Thread(target=lambda: err.append(proc.stderr.read()), daemon=True).start()

    def guard():
        while not done.wait(2.0):
            try:
                if group_rss_mib(proc.pid) > GUARD_MIB:
                    hit.append(1)
                    os.killpg(proc.pid, signal.SIGKILL)
                    return
                if time.monotonic() - t0 > 2 * limit + 600:
                    os.killpg(proc.pid, signal.SIGKILL)
                    return
            except (ProcessLookupError, ValueError, PermissionError):
                return

    threading.Thread(target=guard, daemon=True).start()
    out, trace, lbtrace = [], [], []
    for line in proc.stdout:
        out.append(line)
        if line.startswith("o "):
            trace.append(f"{time.monotonic() - t0:.2f}:{line.split()[1]}")
        elif line.startswith("c LB "):
            lbtrace.append(f"{time.monotonic() - t0:.2f}:{line.split()[2]}")
    proc.wait()
    done.set()
    for _ in range(300):
        if err:
            break
        time.sleep(0.1)
    stdout, stderr = "".join(out), (err[0] if err else "")
    outfile.write_text(stdout)
    row = D.g.parse_run(stdout, stderr)
    row["exit_code"] = proc.returncode
    best = re.findall(r"^o (\d+)", stdout, re.M)
    row["best"] = int(best[-1]) if best else ""
    row["lb"] = D.last_lb(stdout)
    row["o_trace"], row["lb_trace"] = " ".join(trace), " ".join(lbtrace)
    if row.get("status") == "ok" and proc.returncode != 30:
        row["status"] = f"exit{proc.returncode}"
    elif row.get("status") == "no answer" and "INTERRUPTED" in stdout:
        row["status"] = "timeout"
    if hit:
        row["status"] = "memory guard"
    row["guard"] = int(bool(hit))
    if row.get("status") == "ok":
        row["model_error"] = D.check_model(str(path), stdout)
        if row["model_error"]:
            row["status"] = "badmodel"
    j = re.findall(r"^c acdc-encode (\{.*\})", stdout, re.M)
    row["enc"] = j[-1] if j else ""
    return row


# --- a batch ----------------------------------------------------------------------------------------------------------

def frozen():
    (RAW / "bin").mkdir(parents=True, exist_ok=True)
    bins = {}
    for kind, src in SRC.items():
        dst = RAW / "bin" / f"{src.name}_{D.sha(src)}"
        known = sorted((RAW / "bin").glob(f"{src.name}_*"))
        if known and known[0] != dst:  # the first frozen build stays the build of the whole evaluation
            dst = known[0]
        elif not dst.exists():
            shutil.copy2(src, dst)
        bins[kind] = dst
    return bins


def do_run(a):
    if a.detach:  # its own session, with caffeinate tied to it (the batches run for hours)
        RAW.mkdir(parents=True, exist_ok=True)
        log = RAW / f"{a.batch}.log"
        p = subprocess.Popen([sys.executable, "-I", str(Path(__file__).resolve()), "run", "--batch", a.batch,
                              "--max-load", str(a.max_load)], stdout=open(log, "a"), stderr=subprocess.STDOUT,
                             stdin=subprocess.DEVNULL, start_new_session=True, cwd=str(D.SOLVER))
        subprocess.Popen(["caffeinate", "-i", "-s", "-w", str(p.pid)], stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        (RAW / f"{a.batch}.pid").write_text(str(p.pid))
        print(f"batch {a.batch} started, pid {p.pid}, log {log}")
        return 0
    plan = [r for r in csv.DictReader(open(BATCHES)) if r["batch"] == a.batch]
    if not plan:
        sys.exit(f"no batch {a.batch} in {BATCHES}")
    bins = frozen()
    lists = {(r["kind"], r["hash"]): r for r in csv.DictReader(open(RES / "c49_lists.csv"))}
    done = {(r["batch"], r["kind"], r["hash"], r["config"]) for r in csv.DictReader(open(OUT))} if OUT.exists() else set()
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    TMP.mkdir(parents=True, exist_ok=True)
    lock = threading.Lock()
    files, refs = {}, Counter()

    def path_of(inst):
        key = (inst["kind"], inst["hash"])
        with lock:
            if key in files:
                return files[key]
        src = D.REPO / inst["file"]
        if inst["file"].endswith(".xz"):
            tmp = TMP / f"{inst['kind']}_{inst['hash']}.wcnf"
            with open(tmp, "wb") as fh:
                subprocess.run(["xz", "-dc", str(src)], stdout=fh, check=True)
            p = tmp
        else:
            p = src
        with lock:
            files[key] = p
        return p

    def release(inst):
        key = (inst["kind"], inst["hash"])
        with lock:
            refs[key] -= 1
            if refs[key] == 0 and key in files and files[key].parent == TMP:
                files.pop(key).unlink(missing_ok=True)

    def job(inst, cfg):
        try:
            started = time.strftime("%Y-%m-%d %H:%M:%S")
            row = run_one(bins[inst["kind"]], path_of(inst), CONFIGS[cfg], int(inst["limit"]),
                          RAW / "out" / f"{inst['kind']}_{inst['hash']}.{cfg}.txt")
            meta = lists.get((inst["kind"], inst["hash"]), {})
            row.update(batch=a.batch, group=inst["group"], kind=inst["kind"], family=inst["family"], hash=inst["hash"],
                       config=cfg, binary_sha=D.sha(bins[inst["kind"]]), limit=inst["limit"],
                       optimum=meta.get("optimal_cost", ""), best_known=meta.get("best_known_cost", ""),
                       started=started, ended=time.strftime("%Y-%m-%d %H:%M:%S"))
            with lock:
                D.append(OUT, [row], FIELDS)
            print(f"  {inst['family'][:28]:28s} {inst['hash'][:8]} {cfg:4s} {row['status']:12s} user {row.get('user')} "
                  f"best {row.get('best')} rss {int(row.get('rss') or 0) / 2**20:.0f} MiB ({time.strftime('%H:%M:%S')})",
                  flush=True)
        finally:
            release(inst)

    P.wait_for_load(a.max_load)
    print(f"batch {a.batch}: {len(plan)} instances, binaries {[p.name for p in bins.values()]} "
          f"({time.strftime('%Y-%m-%d %H:%M:%S')})", flush=True)
    for lane, _, par in LANES:
        todo = [(inst, cfg) for inst in plan if inst["lane"] == lane for cfg in CONFIGS
                if (a.batch, inst["kind"], inst["hash"], cfg) not in done]
        if not todo:
            continue
        for inst, _ in todo:
            refs[(inst["kind"], inst["hash"])] += 1
        print(f"lane {lane}: {len(todo)} runs, {par} at a time ({time.strftime('%H:%M:%S')})", flush=True)
        with ThreadPoolExecutor(max_workers=par) as ex:
            list(ex.map(lambda t: job(*t), todo))
    print(f"batch {a.batch} ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


# --- the report -------------------------------------------------------------------------------------------------------

def cost_at(trace, seconds):
    best = ""
    for item in trace.split():
        t, c = item.split(":")
        if float(t) <= seconds:
            best = int(c)
    return best


def do_report(a):
    rows = [r for r in csv.DictReader(open(OUT)) if not a.batch or r["batch"] == a.batch]
    by = defaultdict(dict)
    for r in rows:
        by[(r["batch"], r["kind"], r["hash"])][r["config"]] = r
    print("| batch | family | instances | solved: base, acdc, both | time acdc/base where both (geometric mean) | "
          "best cost at 60 min: acdc better, equal, worse | peak memory acdc/base: median, max | problems |")
    print("|---|---|---:|---|---:|---|---|---|")
    groups = defaultdict(list)
    for (batch, kind, h), cfgs in by.items():
        if "base" in cfgs and "acdc" in cfgs:
            groups[(batch, cfgs["base"]["family"], kind)].append(cfgs)
    for (batch, fam, kind), items in sorted(groups.items()):
        sb = sum(c["base"]["status"] == "ok" for c in items)
        sa = sum(c["acdc"]["status"] == "ok" for c in items)
        both = [c for c in items if c["base"]["status"] == "ok" and c["acdc"]["status"] == "ok"]
        ratios = [float(c["acdc"]["user"]) / max(0.01, float(c["base"]["user"])) for c in both]
        gm = (2.718281828 ** (sum(__import__("math").log(x) for x in ratios) / len(ratios))) if ratios else float("nan")
        better = equal = worse = 0
        for c in items:
            ca, cb = cost_at(c["acdc"]["o_trace"], 3600), cost_at(c["base"]["o_trace"], 3600)
            if ca == "" and cb == "":
                continue
            if cb == "" or (ca != "" and ca < cb):
                better += 1
            elif ca == cb:
                equal += 1
            else:
                worse += 1
        mem = sorted(int(c["acdc"]["rss"] or 0) / max(1, int(c["base"]["rss"] or 1)) for c in items)
        probs = [f"{c['acdc']['hash'][:8]} {s}" for c in items for s in (c["base"]["status"], c["acdc"]["status"])
                 if s not in ("ok", "timeout")]
        wrong = [c["acdc"]["hash"][:8] for c in both if c["acdc"]["best"] != c["base"]["best"]]
        if wrong:
            probs.append("different optima: " + " ".join(wrong))
        print(f"| {batch} | {fam} ({kind[:3]}) | {len(items)} | {sb}, {sa}, {len(both)} | {gm:.2f} | "
              f"{better}, {equal}, {worse} | {mem[len(mem) // 2]:.2f}, {mem[-1]:.2f} | {'; '.join(probs) or '-'} |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    p = sub.add_parser("plan")
    p.add_argument("--group", choices=sorted(LIMIT), required=True)
    r = sub.add_parser("run")
    r.add_argument("--batch", required=True)
    r.add_argument("--detach", action="store_true")
    r.add_argument("--max-load", type=float, default=4.0)
    rp = sub.add_parser("report")
    rp.add_argument("--batch", default="")
    a = ap.parse_args(argv[1:])
    return {"plan": do_plan, "run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
