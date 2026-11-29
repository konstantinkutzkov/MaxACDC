#!/usr/bin/env python3
"""C19: the development set (solver/PLAN.md, C19).

    python3 tools/analysis/c19_dev.py generate [--sizes calibration|final]
    python3 tools/analysis/c19_dev.py maxcdcl --group pilot ours [--jobs 6]
    python3 tools/analysis/c19_dev.py select
    python3 tools/analysis/c19_dev.py run --label NAME --binary PATH [--flags=...] [--jobs 6]
    python3 tools/analysis/c19_dev.py report --labels NAME [NAME ...]

The set (agreed 15 Nov): the pilot's instances (tools/analysis/c18_grid.py, the new group) that MaxCDCL needs at least
10 s for or does not solve in 60 s, and our Max 2-SAT and Max-Cut classes (Borchers, the unit-weight Biq Mac instances,
the generated families) where MaxCDCL needs at least 10 s; a limit of 180 s of CPU; seed 1.

MaxCDCL is the fork without switches (as in tools/analysis/maxcdcl_baseline.py) and runs once per instance and seed:
every row goes to results/c19_maxcdcl.csv, whatever its status, with the course of its best cost (o_trace: each o
line stamped with its seconds since the start) and its last lower bound (lb), and a solved run also goes to the store
(results/maxcdcl_baseline.csv, source c19_dev). A pilot instance that MaxCDCL solved within 60 s is read from the store
and not run again. Our runs (-acdc-encode) go to results/c19_dev_<label>.csv, with the complete stdout of each in
results/raw/c19_dev_<label>/ (not committed) and a frozen copy of the binary there.

generate writes our generated families with tools/gen.py into data/generated/c19/ (git-ignored; the commands are in
the first line of each file and in GENERATED below) and converts the Max-Cut edge lists to WCNF with tools/wcnf.py into
data/converted/, as tools/run.py does. The calibration sizes bracket the panel's sizes; the final sizes are chosen from
MaxCDCL's times on them (PLAN.md, C19, step 2).
"""
import argparse
import csv
import gzip
import hashlib
import json
import math
import os
import pty
import re
import shlex
import shutil
import signal
import statistics as stt
import subprocess
import sys
import termios
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))
import c18_grid as G  # noqa: E402
import maxcdcl_baseline as mb  # noqa: E402
from solver_input import original_input_flags  # noqa: E402
from wcnf import read as wcnf_read, write_wcnf  # noqa: E402

g = G.g
SOLVER, REPO = G.SOLVER, G.REPO
RES = SOLVER / "results"
MAXCDCL_CSV = RES / "c19_maxcdcl.csv"
MAXCDCL_RAW = RES / "raw" / "c19_maxcdcl" / "out"  # complete stdout of each MaxCDCL run (not committed)
SET_CSV = RES / "c19_dev_set.csv"
LIMIT = 180
SEED = 1
GEN_DIR = REPO / "data" / "generated" / "c19"
CONV_DIR = REPO / "data" / "converted"
# family -> (gen.py arguments without --seed and -o, size option, calibration sizes, extension)
GENERATED = {
    "gen-random_support": (["paper", "--model", "random_support"], "--vars", [70, 80, 90], "wcnf"),
    "gen-gnp-d16": (["gnp", "--degree", "16"], "--vars", [60, 75, 90, 120, 150], "wcnf"),
    "gen-maxcut-reg3": (["maxcut", "--graph", "regular", "--degree", "3", "--weights", "unit"], "--vertices",
                        [220, 240, 260, 280, 340], "mc"),
    "gen-maxcut-reg4": (["maxcut", "--graph", "regular", "--degree", "4", "--weights", "unit"], "--vertices",
                        [130, 160, 190], "mc"),
    "gen-maxcut-sbm": (["maxcut", "--graph", "sbm", "--blocks", "2", "--p-in", "0.05", "--p-out", "0.2", "--weights",
                        "unit"], "--vertices", [140, 180, 220], "mc"),
}
CAL_SEEDS = [1, 2, 3]
# 16 Nov: 120 and 150 (gnp-d16) and 240 and 260 (maxcut-reg3) added after the first calibration, where no size was
# near 60 s (gnp-d16: medians 9 and 13 s at 75 and 90; maxcut-reg3: 9 s at 220, a timeout at 280)
FIELDS = ["group", "family", "instance", "config", "seed", "limit", "status", "exit_code", "best", "lb", "instructions",
          "real", "user", "conflicts", "decisions", "propagations", "rss", "binary_sha", "commit", "o_trace"]


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()[:12]


def commit():
    return subprocess.run(["git", "rev-parse", "--short", "HEAD"], capture_output=True, text=True,
                          cwd=SOLVER).stdout.strip()


def read(path):
    return g.read_rows(path) if Path(path).exists() else []


def list_sha(items):
    """A short fingerprint of a list of instances, for a label's manifest."""
    return hashlib.sha256("\n".join(sorted(items)).encode()).hexdigest()[:12]


def check_label(raw, settings, rows=(), config=None, grow=()):
    """C21 (the review's Q2.3): a label stands for one binary and one configuration, so that a resumed run cannot
    mix configurations under it. The first run writes `settings` to <raw>/manifest.json; a later run must bring the
    same settings, except that the dicts named in `grow` may gain entries (new named configurations of
    c20_single.py) but not change the old ones. With `config`, every row already written under the label must carry
    that config string, which also covers the labels run before manifests existed."""
    if config is not None:
        other = sorted({r["config"] for r in rows if r.get("config") != config})
        if other:
            sys.exit(f"label {raw.name}: its rows have the configuration {other}, this run {config!r}")
    m = Path(raw) / "manifest.json"
    new = json.loads(json.dumps(settings))  # tuples become lists, as they are read back
    if m.exists():
        old = json.loads(m.read_text())
        if set(old) != set(new):
            sys.exit(f"{m}: settings {sorted(old)}, this run {sorted(new)}")
        for k, v in new.items():
            if k in grow:
                changed = {n: (old[k][n], f) for n, f in v.items() if n in old[k] and old[k][n] != f}
                if changed:
                    sys.exit(f"{m}: configurations changed (before, now): {changed}")
                new[k] = {**old[k], **v}
            elif old[k] != v:
                sys.exit(f"{m}: {k} was {old[k]!r}, this run has {v!r}; a label belongs to one configuration")
    m.write_text(json.dumps(new, indent=1, sort_keys=True) + "\n")


def append(path, rows, fields):
    new = not Path(path).exists()
    with open(path, "a", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=fields, extrasaction="ignore")
        if new:
            w.writeheader()
        for r in rows:
            w.writerow(r)


def raw_name(path, seed):
    """The file name of a run's complete stdout in its raw folder."""
    return re.sub(r"[^A-Za-z0-9_.-]", "_", path) + f".s{seed}.out"


def last_lb(stdout):
    """The last `c LB <bound>` line of a run's stdout, or "" if it printed none."""
    lbs = re.findall(r"^c LB (\d+)", stdout, re.M)
    return int(lbs[-1]) if lbs else ""


def check_model(path, stdout):
    """C21 (the review's Q3.1): the model a solved run prints, against the instance, which is read as a stream (large
    instances need no memory): every hard clause satisfied, and the last o line equal to the cost of the model. The
    default build checks this itself and stops at an assertion; a release build (-DNDEBUG) does not. Returns an error
    message, or "" when the model is right. Both WCNF formats: "h" for a hard clause, or a p line with the top weight."""
    v = "".join(line[1:].strip() for line in stdout.splitlines() if line.startswith("v"))
    costs = re.findall(r"^o (\d+)", stdout, re.M)
    if not v or not costs:
        return "no v line or no o line"
    if set(v) <= {"0", "1"}:  # the compact format of the MaxSAT Evaluation: one character per variable
        value = lambda x: x <= len(v) and v[x - 1] == "1"  # noqa: E731
    else:  # literals
        true = {int(l) for l in v.split() if int(l) > 0}
        value = lambda x: x in true  # noqa: E731
    top, broken, cost = None, 0, 0
    # C46 (22 Nov): the MaxSAT Evaluations' files may be gzipped (*.wcnf.gz), which the solvers read directly
    with (gzip.open(REPO / path, "rt") if str(path).endswith(".gz") else open(REPO / path)) as fh:
        for line in fh:
            t = line.split()
            if not t or line[0] == "c":
                continue
            if t[0] == "p":
                top = int(t[4]) if len(t) > 4 else None
                continue
            hard = t[0] == "h" or (top is not None and int(t[0]) >= top)
            if any(value(abs(int(l))) == (int(l) > 0) for l in t[1:-1]):
                continue
            if hard:
                broken += 1
            else:
                cost += int(t[0])
    if broken:
        return f"the model breaks {broken} hard clause{'s' if broken > 1 else ''}"
    if cost != int(costs[-1]):
        return f"the last o line says {costs[-1]}, the model costs {cost}"
    return ""


def pty_lines(master):
    """The lines read from the master side of a pseudo-terminal until every writer has closed it."""
    buf = b""
    while True:
        try:
            chunk = os.read(master, 65536)
        except OSError:  # EIO: the slave side is closed
            chunk = b""
        if not chunk:
            break
        buf += chunk
        *done, buf = buf.split(b"\n")
        for line in done:
            yield line.decode("utf-8", "replace") + "\n"
    if buf:
        yield buf.decode("utf-8", "replace")
    os.close(master)


def run_one(binary, path, flags, seed, limit, raw_dir=None, pty_stdout=False):
    """One run under /usr/bin/time -l (the solver stops itself at -cpu-lim), as tools/analysis/c18_steps.py, reading
    the output as it comes: each o line (a better solution; the fork flushes it at once) is stamped with the wall-clock
    seconds since the start, in o_trace as "seconds:cost" pairs. With at most 6 runs on the 14 cores of this machine
    the wall clock of a run is close to its CPU time. lb is the last lower bound the solver printed: MaxCDCL first
    asks for a solution cheaper than a target cost that doubles (1, 2, 4, ...), and prints `c LB <bound>` each time
    a target fails; a run that never finds a solution shows its progress only there.

    pty_stdout (C07, step 3, 20 Nov): the solver's standard output is a pseudo-terminal instead of a pipe, so a
    solver that never flushes its o lines (WMaxCDCL 2026 prints them with printf) is line-buffered and its lines
    arrive when printed. Output processing is off, so the lines arrive as written. The search is the same."""
    cmd = ["/usr/bin/time", "-l", str(binary)] + flags + [f"-rnd-seed={seed}", f"-cpu-lim={limit}", str(REPO / path)]
    t0 = time.monotonic()
    if pty_stdout:
        master, slave = pty.openpty()
        attrs = termios.tcgetattr(slave)
        attrs[1] &= ~termios.OPOST  # no \r added to each \n
        termios.tcsetattr(slave, termios.TCSANOW, attrs)
        proc = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=slave, stderr=subprocess.PIPE, text=True,
                                start_new_session=True)
        os.close(slave)
        lines = pty_lines(master)
    else:
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, bufsize=1,
                                start_new_session=True)
        lines = proc.stdout
    err = []
    reader = threading.Thread(target=lambda: err.append(proc.stderr.read()), daemon=True)
    reader.start()
    killer = threading.Timer(2 * limit + 60, lambda: os.killpg(proc.pid, signal.SIGKILL))
    killer.start()
    out, trace, lbtrace = [], [], []
    for line in lines:
        out.append(line)
        if line.startswith("o "):
            trace.append(f"{time.monotonic() - t0:.2f}:{line.split()[1]}")
        elif line.startswith("c LB "):  # C35 (21 Nov): the lower bound's steps, stamped as the o lines (lb_trace)
            lbtrace.append(f"{time.monotonic() - t0:.2f}:{line.split()[2]}")
    proc.wait()
    killer.cancel()
    reader.join(timeout=30)
    for f in (proc.stdout, proc.stderr):
        if f is not None:
            f.close()
    stdout, stderr = "".join(out), (err[0] if err else "")
    if raw_dir is not None:
        (raw_dir / raw_name(path, seed)).write_text(stdout)
    row = g.parse_run(stdout, stderr)
    row["exit_code"] = proc.returncode
    best = re.findall(r"^o (\d+)", stdout, re.M)
    row["best"] = int(best[-1]) if best else ""
    row["lb"] = last_lb(stdout)
    row["o_trace"] = " ".join(trace)
    row["lb_trace"] = " ".join(lbtrace)
    # C20 (17 Nov): with -init-ub=<cost> at the optimum the run only proves that nothing costs less: it exits with 20
    # and prints no model, so that ending is a success and has no model to check
    proof = proc.returncode == 20 and any(f.startswith("-init-ub") for f in flags)
    if row.get("status") == "ok" and proc.returncode != 30 and not proof:
        row["status"] = f"exit{proc.returncode}"
    elif row.get("status") == "no answer" and "INTERRUPTED" in stdout:
        row["status"] = "timeout"
    if row.get("status") == "ok" and not proof:  # C21: the printed model must be right, also from a release build
        row["model_error"] = check_model(path, stdout)
        if row["model_error"]:
            row["status"] = "badmodel"
    j = re.findall(r"^c acdc-encode (\{.*\})", stdout, re.M)
    row["enc"] = j[-1] if j else ""
    return row


# --- the instances --------------------------------------------------------------------------------------------------

def gen_path(fam, size, seed):
    ext = GENERATED[fam][3]
    return GEN_DIR / f"{fam}-{size}" / f"{fam}-{size}_s{seed}.{ext}"


def wcnf_of(path):
    """The WCNF the solvers read: the file itself, or its converted copy for an edge list."""
    p = Path(path)
    if p.suffix == ".mc":
        return CONV_DIR / p.relative_to(REPO).parent / (p.name + ".wcnf")
    return p


def do_generate(a):
    sizes = {f: v[2] for f, v in GENERATED.items()} if a.sizes == "calibration" else final_sizes()
    seeds = CAL_SEEDS if a.sizes == "calibration" else list(range(1, 11))
    made = 0
    for fam, (args, opt, _, ext) in GENERATED.items():
        for size in sizes.get(fam, []):
            for s in seeds:
                out = gen_path(fam, size, s)
                if out.exists():
                    continue
                out.parent.mkdir(parents=True, exist_ok=True)
                subprocess.run([sys.executable, str(SOLVER / "tools" / "gen.py")] + args +
                               [opt, str(size), "--seed", str(s), "-o", str(out)], check=True, cwd=SOLVER / "tools")
                if ext == "mc":
                    w = wcnf_of(out)
                    w.parent.mkdir(parents=True, exist_ok=True)
                    with open(w, "w") as fh:
                        write_wcnf(wcnf_read(str(out), "maxcut"), fh, (f"converted by c19_dev.py from {out.relative_to(REPO)}",))
                made += 1
    print(f"generated {made} instances under {GEN_DIR}")
    return 0


def final_sizes():
    """The final size of each generated family: the calibration size whose median MaxCDCL time over the calibration
    seeds is closest to 60 s within 10 to 180 s (else the one closest to that range)."""
    rows = {(r["instance"]): r for r in read(MAXCDCL_CSV)}
    out = {}
    for fam, (_, _, sizes, _) in GENERATED.items():
        best = None
        for size in sizes:
            ts = []
            for s in CAL_SEEDS:
                r = rows.get(str(wcnf_of(gen_path(fam, size, s)).relative_to(REPO)))
                if r:
                    ts.append(float(r["user"]) if r["status"] == "ok" else 2 * LIMIT)
            if not ts:
                continue
            m = stt.median(ts)
            score = abs(math.log(m / 60)) if 10 <= m <= LIMIT else 10 + abs(math.log(max(m, 0.01) / 60))
            if best is None or score < best[0]:
                best = (score, size)
        if best:
            out[fam] = [best[1]]
    return out


def unit_weights(path):
    """True if every soft clause of the WCNF file weighs 1 (the build handles unweighted instances only)."""
    with open(path) as fh:
        for line in fh:
            t = line.split()
            if not t or t[0] in ("c", "p", "h"):
                continue
            if t[0] != "1":
                return False
    return True


def our_candidates():
    """(family, path) of our classes: Borchers, the unit-weight Biq Mac instances, the generated families."""
    out = []
    for p in sorted((CONV_DIR / "data" / "borchers").rglob("*.wcnf")):
        if not unit_weights(p):
            continue  # the weighted sets (borchers/wcnf/) need a weighted build
        kind = "2sat" if "2satprobs" in str(p) else "3sat" if "3satprobs" in str(p) else "other"
        out.append((f"borchers-{kind}", str(p.relative_to(REPO))))
    for p in sorted((CONV_DIR / "data" / "biqmac").rglob("*.wcnf")):
        if unit_weights(p):
            out.append(("biqmac-" + p.name.split("_")[0].split(".")[0], str(p.relative_to(REPO))))
    for fam in GENERATED:
        for p in sorted(GEN_DIR.glob(f"{fam}-*/*")):
            if p.suffix in (".wcnf", ".mc"):
                out.append((fam, str(wcnf_of(p).relative_to(REPO))))
    return out


def stored_by_path():
    """(path, seed) -> the store's solved row; the store names some instances by a short name (the panel's)."""
    return {(r["path"], int(r["seed"])): r for r in mb.load().values() if r["status"] == "ok"}


def pilot_candidates():
    """(family, path) of the pilot's new instances that MaxCDCL did not solve within 60 s (the others are read from the
    store)."""
    store = stored_by_path()
    return [(fam, path) for _, fam, path in G.new_instances() if (path, SEED) not in store]


# --- MaxCDCL once ---------------------------------------------------------------------------------------------------

def do_maxcdcl(a):
    done = {r["instance"] for r in read(MAXCDCL_CSV)}
    store = stored_by_path()
    jobs = []
    if "ours" in a.group:
        jobs += [("ours", f, p) for f, p in our_candidates()]
    if "pilot" in a.group:
        jobs += [("pilot", f, p) for f, p in pilot_candidates()]
    jobs = [j for j in jobs if j[2] not in done and (j[2], SEED) not in store]
    binary = Path(a.binary)
    bsha, cm = sha(binary), commit()
    MAXCDCL_RAW.mkdir(parents=True, exist_ok=True)
    print(f"{len(jobs)} runs of MaxCDCL to make (binary {bsha}, {LIMIT} s, seed {SEED})", flush=True)
    t0 = time.time()

    def task(j):
        grp, fam, path = j
        row = run_one(binary, path, original_input_flags(binary), SEED, LIMIT, MAXCDCL_RAW)
        row.update(group=grp, family=fam, instance=path, config="plain", seed=SEED, limit=LIMIT, binary_sha=bsha,
                   commit=cm)
        return row

    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for k, row in enumerate(ex.map(task, jobs), 1):
            append(MAXCDCL_CSV, [row], FIELDS)
            if row["status"] == "ok":
                srow = {f: row.get(f, "") for f in mb.FIELDS}
                srow.update(path=row["instance"], optimum=row["best"], source="c19_dev")
                if (row["instance"], SEED) not in stored_by_path():
                    mb.append([srow])
            if k % 20 == 0 or k == len(jobs):
                print(f"  {k}/{len(jobs)} runs, {time.time() - t0:.0f} s", flush=True)
    return 0


# --- the set --------------------------------------------------------------------------------------------------------

def maxcdcl_rows():
    """instance -> MaxCDCL's row at 180 s (c19_maxcdcl.csv), or its solved row from the store."""
    out = {}
    for (path, seed), r in stored_by_path().items():
        if seed == SEED:
            out[path] = dict(r, best=r["optimum"])
    for r in read(MAXCDCL_CSV):
        out.setdefault(r["instance"], r)
    return out


def do_select(a):
    m = maxcdcl_rows()
    rows = []
    fams = {}
    for _, fam, path in G.new_instances():
        fams[path] = ("pilot", fam)
    final = {f: v[0] for f, v in final_sizes().items()}
    for fam, path in our_candidates():
        if fam in GENERATED and f"/{fam}-{final.get(fam)}/" not in path:
            continue  # a generated family enters at its final size only
        fams[path] = ("ours", fam)
    for path, (grp, fam) in fams.items():
        r = m.get(path)
        if r is None:
            continue
        hard = r["status"] != "ok" or float(r["user"]) >= 10
        if r["status"] not in ("ok", "timeout"):
            hard = False
        if hard:
            rows.append(dict(group=grp, family=fam, instance=path, maxcdcl_status=r["status"],
                             maxcdcl_user=r["user"], maxcdcl_best=r["best"]))
    rows.sort(key=lambda r: (r["group"], r["family"], r["instance"]))
    with open(SET_CSV, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=list(rows[0]))
        w.writeheader()
        w.writerows(rows)
    by = {}
    for r in rows:
        k = (r["group"], r["family"])
        by.setdefault(k, [0, 0])
        by[k][0 if r["maxcdcl_status"] == "ok" else 1] += 1
    print(f"{len(rows)} instances in {SET_CSV.relative_to(SOLVER)} (solved by MaxCDCL in 10-180 s / not solved):")
    for k, v in sorted(by.items()):
        print(f"  {k[0]:5s} {k[1]:20s} {v[0]:4d} {v[1]:4d}")
    return 0


# --- our runs -------------------------------------------------------------------------------------------------------

def do_run(a):
    out_csv = RES / f"c19_dev_{a.label}.csv"
    raw = RES / "raw" / f"c19_dev_{a.label}"
    (raw / "out").mkdir(parents=True, exist_ok=True)
    frozen = raw / "maxacdc"
    bsha = sha(a.binary)
    if frozen.exists() and sha(frozen) != bsha:
        sys.exit(f"{frozen} holds another binary; a label belongs to one binary")
    if not frozen.exists():
        shutil.copy2(a.binary, frozen)
    cm = commit()
    extra = shlex.split(a.flags) if a.flags else []
    config = " ".join(["encode"] + extra)
    check_label(raw, dict(binary=bsha, flags=extra, seed=SEED, limit=LIMIT,
                          instances=list_sha(r["instance"] for r in read(SET_CSV))), read(out_csv), config)
    done = {r["instance"] for r in read(out_csv)}
    jobs = [r for r in read(SET_CSV) if r["instance"] not in done]
    print(f"{len(jobs)} runs to make (label {a.label}, binary {bsha}, {config}, {LIMIT} s)", flush=True)
    t0 = time.time()

    def task(r):
        row = run_one(frozen, r["instance"], ["-acdc-encode"] + extra, SEED, LIMIT, raw / "out")
        row.update(group=r["group"], family=r["family"], instance=r["instance"], config=config, seed=SEED,
                   limit=LIMIT, binary_sha=bsha, commit=cm)
        return row

    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for k, row in enumerate(ex.map(task, jobs), 1):
            append(out_csv, [row], FIELDS)
            if k % 20 == 0 or k == len(jobs):
                print(f"  {k}/{len(jobs)} runs, {time.time() - t0:.0f} s", flush=True)
    return 0


def do_report(a):
    S = read(SET_CSV)
    m = maxcdcl_rows()
    runs = {lab: {r["instance"]: r for r in read(RES / f"c19_dev_{lab}.csv")} for lab in a.labels}
    ok = lambda r: r is not None and r["status"] == "ok"  # noqa: E731
    geo = lambda xs: math.exp(sum(math.log(x) for x in xs) / len(xs)) if xs else float("nan")  # noqa: E731
    cost = lambda r: int(r["best"]) if r["best"] != "" else math.inf  # noqa: E731  (no solution: worse than any)
    bound = lambda r: int(r.get("lb") or 0)  # noqa: E731  (no `c LB` line: the trivial bound 0)
    fam = {}
    for r in S:
        fam.setdefault((r["group"], r["family"]), []).append(r["instance"])
    print(f"The development set: {len(S)} instances, {LIMIT} s, seed {SEED}; MaxCDCL from results/c19_maxcdcl.csv and "
          "the store. Where neither solves, each run is compared with MaxCDCL's on its best cost (lower is better; no "
          "solution is worse than any) and on its lower bound (higher is better): better / equal / worse.\n")
    print("| group | family | instances | solved: MaxCDCL | " + " | ".join(a.labels) + " | instructions / MaxCDCL "
          "(both solve): " + " | ".join(a.labels) + " | neither solves, best cost: " + " | ".join(a.labels) +
          " | neither solves, lower bound: " + " | ".join(a.labels) + " |")
    print("|---|---|---:|---:|" + "---:|" * (4 * len(a.labels)))
    for (grp, f), ks in sorted(fam.items()):
        cells = [str(sum(ok(m.get(k)) for k in ks))]
        cells += [str(sum(ok(runs[lab].get(k)) for k in ks)) for lab in a.labels]
        for lab in a.labels:
            both = [k for k in ks if ok(m.get(k)) and ok(runs[lab].get(k))]
            cells.append(f"{geo([float(runs[lab][k]['instructions']) / float(m[k]['instructions']) for k in both]):.2f}"
                         f" ({len(both)})" if both else "-")
        for measure, better in ((cost, lambda x, y: x < y), (bound, lambda x, y: x > y)):
            for lab in a.labels:
                b = e = w = 0
                for k in ks:
                    r, q = runs[lab].get(k), m.get(k)
                    if r is None or q is None or ok(r) or ok(q):
                        continue
                    x, y = measure(r), measure(q)
                    b, e, w = b + better(x, y), e + (x == y), w + better(y, x)
                cells.append(f"{b} / {e} / {w}")
        print(f"| {grp} | {f} | {len(ks)} | " + " | ".join(cells) + " |")
    wrong = [(lab, k) for lab in a.labels for k, r in runs[lab].items() if ok(r) and ok(m.get(k))
             and str(r["best"]) != str(m[k]["best"])]
    known = {}  # instance -> the cheapest solution any run found; no lower bound may exceed it
    for rows in [m] + list(runs.values()):
        for k, r in rows.items():
            if r.get("best", "") != "":
                known[k] = min(known.get(k, math.inf), int(r["best"]))
    above = [(name, k) for name, rows in [("MaxCDCL", m)] + list(runs.items()) for k, r in rows.items()
             if r.get("lb", "") != "" and k in known and int(r["lb"]) > known[k]]
    bad = [(lab, r["status"]) for lab in a.labels for r in runs[lab].values() if r["status"] not in ("ok", "timeout")]
    print(f"\noptima that differ from MaxCDCL's: {len(wrong)} {wrong[:3]}; lower bounds above a solution's cost: "
          f"{len(above)} {above[:3]}; runs with another status: {len(bad)}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("generate")
    p.add_argument("--sizes", choices=["calibration", "final"], default="calibration")
    p = sub.add_parser("maxcdcl")
    p.add_argument("--group", nargs="+", choices=["pilot", "ours"], default=["ours", "pilot"])
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--binary", default=str(g.DEFAULT_BINARY))
    sub.add_parser("select")
    p = sub.add_parser("run")
    p.add_argument("--label", required=True)
    p.add_argument("--binary", required=True)
    p.add_argument("--flags", default="", help="switches after -acdc-encode; give them as --flags=...")
    p.add_argument("--jobs", type=int, default=6)
    p = sub.add_parser("report")
    p.add_argument("--labels", nargs="+", required=True)
    a = ap.parse_args(argv[1:])
    return {"generate": do_generate, "maxcdcl": do_maxcdcl, "select": do_select, "run": do_run,
            "report": do_report}[a.cmd](a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
