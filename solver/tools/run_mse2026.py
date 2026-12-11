#!/usr/bin/env python3
"""Resumable, family-stratified batch benchmark runner for MSE 2026 Exact tracks.

Supports both official MaxSAT Evaluation 2026 Exact tracks stored under
data/mse/collection/ and indexed by data/mse/metadata/{meta,base}.db:
  - weighted   : 2026-exact-weighted   (609 instances, 45 families) -> wmaxacdc_release
  - unweighted : 2026-exact-unweighted (607 instances, 65 families) -> maxacdc_release

Key design properties:
  - Deterministic, family-stratified ordering (round-robin across families,
    hash-ordered within each family) so every overnight batch is representative.
  - Paired interleaved execution (plain and ACDC arms of each instance run
    back-to-back under the same machine load/thermal conditions).
  - On-the-fly streaming decompression from data/mse/collection/*.zip (or
    files/) into a per-run temp directory outside the solver timer, unlinked
    immediately once both arms of an instance finish.
  - Exact CPU (user + sys), wall time, peak RSS, peak memory footprint, and
    hardware instructions retired via macOS `/usr/bin/time -l`, plus a live
    per-process RSS watchdog (libproc on macOS) and hard wall-clock guard.
  - Incremental lock-protected CSV flushing, raw log archival, live exactness
    cross-checks (paired arm + meta.db known optima), graceful dispatch stop
    (--stop-dispatch-hours) so no partial 1-hour run is wasted, and a built-in
    --summary report with solved count, PAR-2, and common-solved average CPU
    time at 1m/5m/10m/20m/30m/40m/50m/60m.

Examples:
  # Dry run & manifest generation (no solver runs):
  python3 solver/tools/run_mse2026.py --track weighted --dry-run

  # Overnight 8.5h batch on 6 P-cores (stops dispatching new instances at 7.5h):
  caffeinate -i -m -s python3 solver/tools/run_mse2026.py \\
      --track weighted --workers 6 --limit 3600 --stop-dispatch-hours 7.5

  # Inspect progress and metrics at 1m/5m/10m/20m/30m/40m/50m/60m anytime:
  python3 solver/tools/run_mse2026.py --track weighted --summary
"""

import argparse
import atexit
import collections
import concurrent.futures
import csv
import ctypes
import json
import lzma
import os
import re
import shutil
import signal
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
META_DB = REPO / "data" / "mse" / "metadata" / "meta.db"
BASE_DB = REPO / "data" / "mse" / "metadata" / "base.db"
COLLECTION_DIR = REPO / "data" / "mse" / "collection"
FILES_DIR = COLLECTION_DIR / "files"
RESULTS_DIR = REPO / "solver" / "results"

TRACK_SPECS = {
    "weighted": {
        "track_name": "2026-exact-weighted",
        "binary": REPO / "solver" / "wmaxacdc" / "code" / "simp" / "wmaxacdc_release",
        "configs": [
            ("plain", ["-no-acdc-low-degree"]),
            ("wmaxacdc", [
                "-no-acdc-low-degree",
                "-acdc-lazy",
                "-acdc-max-delay=5",
                "-acdc-gate-hard-only",
                "-acdc-nonstrict",
                "-acdc-lk-cache",
                "-acdc-min-soft-pct=1",
            ]),
        ],
    },
    "unweighted": {
        "track_name": "2026-exact-unweighted",
        "binary": REPO / "solver" / "maxacdc" / "code" / "simp" / "maxacdc_release",
        "configs": [
            ("plain", ["-no-acdc-low-degree"]),
            ("maxacdc", [
                "-no-acdc-low-degree",
                "-acdc-encode",
                "-acdc-lazy",
                "-acdc-max-delay=5",
                "-acdc-gate-hard-only",
                "-acdc-nonstrict",
                "-acdc-lk-cache",
                "-acdc-min-soft-pct=1",
            ]),
        ],
    },
}

MANIFEST_FIELDS = [
    "idx", "family", "hash", "submitted_in", "submitted_as",
    "optimal_cost", "best_known_cost", "unsat",
    "variables", "h_clauses", "s_clauses",
]

CSV_FIELDS = [
    "idx", "family", "hash", "submitted_as", "config", "git_hash", "limit_s",
    "status", "rc", "cpu_s", "user_s", "sys_s", "wall_s",
    "rss_mb", "footprint_mb", "instructions",
    "optimum", "best_ub", "last_lb", "meta_opt", "opt_check",
    "conflicts", "decisions", "propagations",
    "lazy_cons", "lazy_confl", "pre_lk_confl",
    "lk_checks", "lk_skipped", "lk_confl", "lk_cores", "lk_units",
    "pre_props", "pre_confl", "init_cpu", "rebuild_cpu",
]

HORIZONS = [
    ("1m", 60),
    ("5m", 300),
    ("10m", 600),
    ("20m", 1200),
    ("30m", 1800),
    ("40m", 2400),
    ("50m", 3000),
    ("60m", 3600),
]


# ---------------------------------------------------------------------------
# macOS libproc live RSS helper (no subprocess spawning; safe fallback if denied)
# ---------------------------------------------------------------------------
class _ProcTaskInfo(ctypes.Structure):
    _fields_ = [
        ("pti_virtual_size", ctypes.c_uint64),
        ("pti_resident_size", ctypes.c_uint64),
        ("pti_total_user", ctypes.c_uint64),
        ("pti_total_system", ctypes.c_uint64),
        ("pti_threads_user", ctypes.c_uint64),
        ("pti_threads_system", ctypes.c_uint64),
        ("pti_policy", ctypes.c_int32),
        ("pti_faults", ctypes.c_int32),
        ("pti_pageins", ctypes.c_int32),
        ("pti_cow_faults", ctypes.c_int32),
        ("pti_messages_sent", ctypes.c_int32),
        ("pti_messages_received", ctypes.c_int32),
        ("pti_syscalls_mach", ctypes.c_int32),
        ("pti_syscalls_unix", ctypes.c_int32),
        ("pti_csw", ctypes.c_int32),
        ("pti_threadnum", ctypes.c_int32),
        ("pti_numrunning", ctypes.c_int32),
        ("pti_priority", ctypes.c_int32),
    ]


_LIBSYS = None
if sys.platform == "darwin":
    try:
        _LIBSYS = ctypes.CDLL("/usr/lib/libSystem.B.dylib")
    except OSError:
        _LIBSYS = None


def subtree_rss_mb(parent_pid: int) -> float:
    """Return total resident set size (MiB) of parent_pid's direct children on macOS."""
    if _LIBSYS is None:
        return 0.0
    try:
        buf = (ctypes.c_int * 64)()
        nbytes = _LIBSYS.proc_listchildpids(parent_pid, buf, ctypes.sizeof(buf))
        if nbytes <= 0:
            return 0.0
        total = 0
        info = _ProcTaskInfo()
        sz = ctypes.sizeof(info)
        for i in range(nbytes // 4):
            cpid = buf[i]
            if cpid > 0 and _LIBSYS.proc_pidinfo(cpid, 4, 0, ctypes.byref(info), sz) == sz:
                total += info.pti_resident_size
        return total / (1024.0 * 1024.0)
    except Exception:
        return 0.0


# ---------------------------------------------------------------------------
# Manifest generation & archive resolution
# ---------------------------------------------------------------------------
def build_or_load_manifest(track_key: str, manifest_path: Path) -> list[dict]:
    if manifest_path.exists():
        with open(manifest_path, newline="") as f:
            return list(csv.DictReader(f))

    track_name = TRACK_SPECS[track_key]["track_name"]
    meta = sqlite3.connect(f"file:{META_DB}?mode=ro", uri=True)
    base = sqlite3.connect(f"file:{BASE_DB}?mode=ro", uri=True)

    base_map = {
        h: (v, hc, sc)
        for h, v, hc, sc in base.execute(
            "SELECT hash, variables, h_clauses, s_clauses FROM features"
        )
    }

    rows = meta.execute(
        """
        SELECT f.hash, f.family, f.submitted_in, f.submitted_as,
               f.optimal_cost, f.best_known_cost, f.unsat
        FROM features f
        JOIN used_in u ON f.hash = u.hash
        WHERE u.value = ?
        """,
        (track_name,),
    ).fetchall()
    meta.close()
    base.close()

    by_fam = collections.defaultdict(list)
    for h, fam, sub_in, sub_as, opt_c, best_c, unsat in rows:
        fam = fam or "unknown"
        v, hc, sc = base_map.get(h, ("", "", ""))
        by_fam[fam].append({
            "family": fam,
            "hash": h,
            "submitted_in": sub_in or "",
            "submitted_as": sub_as or "",
            "optimal_cost": "" if opt_c in (None, "unknown", "") else str(opt_c),
            "best_known_cost": "" if best_c in (None, "unknown", "") else str(best_c),
            "unsat": unsat or "",
            "variables": "" if v is None else str(v),
            "h_clauses": "" if hc is None else str(hc),
            "s_clauses": "" if sc is None else str(sc),
        })

    # Hash-ordered within each family (unbiased difficulty spread),
    # then round-robin across families sorted by (-size, family_name).
    fam_order = sorted(by_fam.keys(), key=lambda f: (-len(by_fam[f]), f))
    for f in fam_order:
        by_fam[f].sort(key=lambda r: r["hash"])

    ordered = []
    pos = 0
    while len(ordered) < len(rows):
        for f in fam_order:
            lst = by_fam[f]
            if pos < len(lst):
                ordered.append(lst[pos])
        pos += 1

    manifest_path.parent.mkdir(parents=True, exist_ok=True)
    with open(manifest_path, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=MANIFEST_FIELDS)
        w.writeheader()
        for idx, rec in enumerate(ordered, 1):
            rec["idx"] = str(idx)
            w.writerow(rec)

    return ordered


class ArchiveIndex:
    """Maps instance hash -> (source_kind, path_or_zip, member_name)."""

    def __init__(self):
        self._extracted: dict[str, Path] = {}
        self._zip_entry: dict[str, tuple[Path, str]] = {}
        self._lock = threading.Lock()

        if FILES_DIR.exists():
            for p in FILES_DIR.iterdir():
                if p.is_file():
                    h = p.name.split(".")[0]
                    # Prefer plain .wcnf over .wcnf.xz if both exist
                    if h not in self._extracted or p.suffix == ".wcnf":
                        self._extracted[h] = p

        for zp in sorted(COLLECTION_DIR.glob("*.zip")):
            with zipfile.ZipFile(zp) as zf:
                for name in zf.namelist():
                    h = Path(name).name.split(".")[0]
                    if h not in self._zip_entry:
                        self._zip_entry[h] = (zp, name)

    def has(self, h: str) -> bool:
        return h in self._extracted or h in self._zip_entry

    def materialize(self, h: str, tmp_dir: Path) -> tuple[Path, bool]:
        """Return (plain_wcnf_path, should_unlink_after_use)."""
        if h in self._extracted:
            p = self._extracted[h]
            if p.suffix == ".wcnf":
                return p, False
            dst = tmp_dir / f"{h}.wcnf"
            if p.name.endswith(".xz"):
                with lzma.open(p, "rb") as src, open(dst, "wb") as out:
                    shutil.copyfileobj(src, out, 1024 * 1024)
                return dst, True
            return p, False

        if h not in self._zip_entry:
            raise FileNotFoundError(f"Hash {h} not found in {COLLECTION_DIR}")

        zp, member = self._zip_entry[h]
        dst = tmp_dir / f"{h}.wcnf"
        # Serialize zip open briefly (fast); decompression streams independently.
        with zipfile.ZipFile(zp) as zf:
            with zf.open(member, "r") as zraw:
                if member.endswith(".xz"):
                    with lzma.open(zraw, "rb") as src, open(dst, "wb") as out:
                        shutil.copyfileobj(src, out, 1024 * 1024)
                else:
                    with open(dst, "wb") as out:
                        shutil.copyfileobj(zraw, out, 1024 * 1024)
        return dst, True


# ---------------------------------------------------------------------------
# Single-run execution & parsing
# ---------------------------------------------------------------------------
def kill_pg(pgid: int, sig: int) -> None:
    try:
        os.killpg(pgid, sig)
    except ProcessLookupError:
        pass
    except PermissionError:
        pass


def parse_solver_output(log_path: Path, stderr_text: str, rc: int, wall_s: float,
                        memout: bool, wall_timeout: bool, limit_s: int,
                        rec: dict, cfg_name: str) -> dict:
    # Read log while skipping potentially huge `v ` model lines for regex speed.
    kept_lines = []
    with open(log_path, "r", errors="replace") as f:
        for ln in f:
            if not ln.startswith("v "):
                kept_lines.append(ln)
    out = "".join(kept_lines)

    m_user = re.search(r"([\d.]+)\s+user", stderr_text)
    m_sys = re.search(r"([\d.]+)\s+sys", stderr_text)
    m_rss = re.search(r"(\d+)\s+maximum resident set size", stderr_text)
    m_fp = re.search(r"(\d+)\s+peak memory footprint", stderr_text)
    m_inst = re.search(r"(\d+)\s+instructions retired", stderr_text)

    user_s = float(m_user.group(1)) if m_user else wall_s
    sys_s = float(m_sys.group(1)) if m_sys else 0.0
    cpu_s = user_s + sys_s
    rss_mb = int(m_rss.group(1)) / (1024.0 * 1024.0) if m_rss else 0.0
    fp_mb = int(m_fp.group(1)) / (1024.0 * 1024.0) if m_fp else 0.0
    inst = int(m_inst.group(1)) if m_inst else 0

    m_git = re.search(r"^c Git Commit Hash:(\S+)", out, re.M)
    git_hash = m_git.group(1) if m_git else ""

    if memout:
        status = "MEMOUT"
    elif "s OPTIMUM FOUND" in out:
        status = "OPT"
    elif "s UNSATISFIABLE" in out:
        status = "UNSAT"
    elif wall_timeout or cpu_s >= limit_s - 5.0 or "INTERRUPTED" in out:
        status = "TO"
    elif rc not in (0, 10, 20, 30):
        status = f"ERR({rc})"
    else:
        status = "TO"

    os_ = re.findall(r"^o (-?\d+)\s*$", out, re.M)
    lbs = re.findall(r"^c LB (\d+)", out, re.M)
    confls = re.findall(r"^c conflicts\s*:\s*(\d+)", out, re.M)
    decs = re.findall(r"^c decisions\s*:\s*(\d+)", out, re.M)
    props = re.findall(r"^c propagations\s*:\s*(\d+)", out, re.M)

    m_lazy = re.search(r"^c acdc-lazy (\{.*\})\s*$", out, re.M)
    lz = {}
    if m_lazy:
        try:
            lz = json.loads(m_lazy.group(1))
        except json.JSONDecodeError:
            lz = {}

    best_ub = os_[-1] if os_ else ""
    optimum = best_ub if status == "OPT" else ""
    meta_opt = rec.get("optimal_cost", "")
    meta_unsat = rec.get("unsat", "")

    opt_check = ""
    if status == "OPT":
        if meta_unsat == "yes":
            opt_check = "META_MISMATCH(unsat)"
        elif meta_opt:
            opt_check = "ok" if optimum == meta_opt else f"META_MISMATCH({optimum}!={meta_opt})"
    elif status == "UNSAT":
        if meta_unsat == "no" and meta_opt:
            opt_check = f"META_MISMATCH(UNSAT!=opt:{meta_opt})"
        elif meta_unsat == "yes":
            opt_check = "ok"

    # Unify lazy_cons between weighted (strict + ns) and unweighted (cons)
    if "cons" in lz:
        lazy_cons = int(lz.get("cons", 0))
    else:
        lazy_cons = int(lz.get("strict", 0)) + int(lz.get("ns", 0))

    return {
        "idx": rec["idx"],
        "family": rec["family"],
        "hash": rec["hash"],
        "submitted_as": rec["submitted_as"],
        "config": cfg_name,
        "git_hash": git_hash,
        "limit_s": limit_s,
        "status": status,
        "rc": rc,
        "cpu_s": f"{cpu_s:.3f}",
        "user_s": f"{user_s:.3f}",
        "sys_s": f"{sys_s:.3f}",
        "wall_s": f"{wall_s:.3f}",
        "rss_mb": f"{rss_mb:.1f}",
        "footprint_mb": f"{fp_mb:.1f}",
        "instructions": inst,
        "optimum": optimum,
        "best_ub": best_ub,
        "last_lb": lbs[-1] if lbs else "",
        "meta_opt": meta_opt,
        "opt_check": opt_check,
        "conflicts": int(confls[-1]) if confls else 0,
        "decisions": int(decs[-1]) if decs else 0,
        "propagations": int(props[-1]) if props else 0,
        "lazy_cons": lazy_cons,
        "lazy_confl": int(lz.get("conflicts", 0)),
        "pre_lk_confl": int(lz.get("pre_lk_confl", 0)),
        "lk_checks": int(lz.get("lk_checks", 0)),
        "lk_skipped": int(lz.get("lk_skipped", 0)),
        "lk_confl": int(lz.get("lk_confl", 0)),
        "lk_cores": int(lz.get("lk_cores", 0)),
        "lk_units": int(lz.get("lk_units", 0)),
        "pre_props": int(lz.get("pre_props", 0)),
        "pre_confl": int(lz.get("pre_confl", 0)),
        "init_cpu": lz.get("init_cpu", 0),
        "rebuild_cpu": lz.get("rebuild_cpu", 0),
    }


_ACTIVE_PGIDS_LOCK = threading.Lock()
_ACTIVE_PGIDS: set[int] = set()


def _kill_all_active_pgids() -> None:
    with _ACTIVE_PGIDS_LOCK:
        pgids = list(_ACTIVE_PGIDS)
    for pg in pgids:
        kill_pg(pg, signal.SIGKILL)


def run_one(binary: Path, flags: list[str], wcnf_path: Path, log_path: Path,
            limit_s: int, mem_mb: int, rec: dict, cfg_name: str) -> dict:
    cmd = ["/usr/bin/time", "-l", str(binary), *flags, f"-cpu-lim={limit_s}", str(wcnf_path)]
    log_path.parent.mkdir(parents=True, exist_ok=True)
    hard_wall = limit_s + 180.0
    memout = False
    wall_timeout = False
    t0 = time.monotonic()

    with open(log_path, "wb") as log_fh:
        proc = subprocess.Popen(
            cmd,
            stdout=log_fh,
            stderr=subprocess.PIPE,
            start_new_session=True,
        )
        pgid = proc.pid
        with _ACTIVE_PGIDS_LOCK:
            _ACTIVE_PGIDS.add(pgid)
        try:
            while True:
                try:
                    proc.wait(timeout=2.0)
                    break
                except subprocess.TimeoutExpired:
                    elapsed = time.monotonic() - t0
                    if mem_mb > 0 and subtree_rss_mb(proc.pid) > mem_mb:
                        memout = True
                        kill_pg(pgid, signal.SIGKILL)
                        proc.wait()
                        break
                    if elapsed > hard_wall:
                        wall_timeout = True
                        kill_pg(pgid, signal.SIGTERM)
                        try:
                            proc.wait(timeout=5.0)
                        except subprocess.TimeoutExpired:
                            kill_pg(pgid, signal.SIGKILL)
                            proc.wait()
                        break
            err_bytes = proc.stderr.read() if proc.stderr else b""
            rc = proc.returncode
        finally:
            with _ACTIVE_PGIDS_LOCK:
                _ACTIVE_PGIDS.discard(pgid)

    wall_s = time.monotonic() - t0
    stderr_text = err_bytes.decode("utf-8", errors="replace")
    return parse_solver_output(log_path, stderr_text, rc, wall_s,
                               memout, wall_timeout, limit_s, rec, cfg_name)


# ---------------------------------------------------------------------------
# Summary & survival reporting (solved, PAR-2, common avg at 1m..60m)
# ---------------------------------------------------------------------------
def print_summary(manifest: list[dict], csv_path: Path, cfg_names: list[str], limit_s: int,
                  min_soft_pct: float = 0.0) -> None:
    if not csv_path.exists():
        print(f"No results file yet at {csv_path}")
        return

    with open(csv_path, newline="") as f:
        rows = list(csv.DictReader(f))

    by_hc = {(r["hash"], r["config"]): r for r in rows}
    rec_by_h = {r["hash"]: r for r in manifest}
    hashes = [r["hash"] for r in manifest]

    # Exactness verification (arm-vs-arm and vs meta.db)
    arm_mismatches = 0
    meta_mismatches = 0
    for h in hashes:
        opts = {}
        statuses = {}
        for c in cfg_names:
            r = by_hc.get((h, c))
            if not r:
                continue
            statuses[c] = r["status"]
            if r["status"] == "OPT" and r["optimum"] != "":
                opts[c] = r["optimum"]
            if r.get("opt_check", "").startswith("META_MISMATCH"):
                meta_mismatches += 1
                print(f"!!! META MISMATCH {h[:10]} ({rec_by_h[h]['family']}) {c}: {r['opt_check']}")
        if len(set(opts.values())) > 1 or ("OPT" in statuses.values() and "UNSAT" in statuses.values()):
            arm_mismatches += 1
            print(f"!!! ARM MISMATCH {h[:10]} ({rec_by_h[h]['family']}): statuses={statuses}, opts={opts}")

    complete = [h for h in hashes if all((h, c) in by_hc for c in cfg_names)]
    print(f"\n=== Progress: {len(complete)}/{len(hashes)} complete paired instances "
          f"({len(rows)} total runs) | Exactness: {arm_mismatches} arm / {meta_mismatches} meta mismatches ===")
    if not complete:
        return

    def solved_within(r: dict, cutoff: float) -> bool:
        return r["status"] in ("OPT", "UNSAT") and (
            cutoff >= limit_s or float(r["cpu_s"]) <= cutoff
        )

    # Time-horizon table (solved, PAR-2, and common-solved avg CPU at 1m/5m/10m/20m/30m/40m/50m/60m)
    active_horizons = [(lbl, sec) for lbl, sec in HORIZONS if sec <= limit_s]
    if not active_horizons or active_horizons[-1][1] != limit_s:
        active_horizons.append((f"{limit_s}s", limit_s))

    def print_horizon_table(title: str, subset: list[str]) -> None:
        print(f"\n=== {title} (N = {len(subset)} complete paired instances) ===")
        if len(cfg_names) == 2:
            c0, c1 = cfg_names
            hdr = (
                f"  {'Bin':>4s} | {c0 + ' Sol':>13s} | {c1 + ' Sol':>13s} | {'dSol':>4s}"
                f" | {c0 + ' PAR2':>11s} | {c1 + ' PAR2':>13s} | {'dPAR2':>7s}"
                f" | {'Comm':>4s} | {c0 + ' Avg':>10s} | {c1 + ' Avg':>12s} | {'Ratio':>6s}"
            )
            print(hdr)
            print("  " + "-" * (len(hdr) - 2))
            for lbl, sec in active_horizons:
                s0 = sum(1 for h in subset if solved_within(by_hc[(h, c0)], sec))
                s1 = sum(1 for h in subset if solved_within(by_hc[(h, c1)], sec))
                p0 = sum(float(by_hc[(h, c0)]["cpu_s"]) if solved_within(by_hc[(h, c0)], sec) else 2.0 * sec for h in subset) / len(subset)
                p1 = sum(float(by_hc[(h, c1)]["cpu_s"]) if solved_within(by_hc[(h, c1)], sec) else 2.0 * sec for h in subset) / len(subset)
                dpar2 = ((p1 - p0) / p0 * 100.0) if p0 > 0 else 0.0
                common_h = [h for h in subset if solved_within(by_hc[(h, c0)], sec) and solved_within(by_hc[(h, c1)], sec)]
                if common_h:
                    a0 = sum(float(by_hc[(h, c0)]["cpu_s"]) for h in common_h) / len(common_h)
                    a1 = sum(float(by_hc[(h, c1)]["cpu_s"]) for h in common_h) / len(common_h)
                    a0_s = f"{a0:9.2f}s"
                    a1_s = f"{a1:11.2f}s"
                    ratio_s = f"{a0 / a1:5.2f}x" if a1 > 0 else (" 1.00x" if a0 == 0 else "   inf")
                else:
                    a0_s, a1_s, ratio_s = f"{'-':>10s}", f"{'-':>12s}", f"{'-':>6s}"
                c0_sol = f"{s0:4d} ({100.0 * s0 / len(subset):5.1f}%)"
                c1_sol = f"{s1:4d} ({100.0 * s1 / len(subset):5.1f}%)"
                print(
                    f"  {lbl:>4s} | {c0_sol:>13s} | {c1_sol:>13s} | {s1 - s0:+4d}"
                    f" | {p0:10.2f}s | {p1:12.2f}s | {dpar2:+6.2f}%"
                    f" | {len(common_h):4d} | {a0_s} | {a1_s} | {ratio_s}"
                )
        else:
            hdr = (
                f"  {'Bin':>4s} | "
                + " | ".join(f"{c + ' Sol':>13s} {c + ' PAR2':>11s} {c + ' Avg':>10s}" for c in cfg_names)
                + f" | {'Comm':>4s}"
            )
            print(hdr)
            print("  " + "-" * (len(hdr) - 2))
            for lbl, sec in active_horizons:
                common_h = [h for h in subset if all(solved_within(by_hc[(h, c)], sec) for c in cfg_names)]
                parts = []
                for c in cfg_names:
                    cnt = sum(1 for h in subset if solved_within(by_hc[(h, c)], sec))
                    par2 = sum(float(by_hc[(h, c)]["cpu_s"]) if solved_within(by_hc[(h, c)], sec) else 2.0 * sec for h in subset) / len(subset)
                    avg_s = f"{sum(float(by_hc[(h, c)]['cpu_s']) for h in common_h) / len(common_h):9.2f}s" if common_h else f"{'-':>10s}"
                    sol_s = f"{cnt:4d} ({100.0 * cnt / len(subset):5.1f}%)"
                    parts.append(f"{sol_s:>13s} {par2:10.2f}s {avg_s}")
                print(f"  {lbl:>4s} | " + " | ".join(parts) + f" | {len(common_h):4d}")

    print_horizon_table("Time-Horizon Comparison", complete)

    if min_soft_pct > 0.0:
        qualified = [
            h for h in complete
            if int(rec_by_h[h]["variables"]) == 0
            or 100.0 * int(rec_by_h[h]["s_clauses"]) >= min_soft_pct * int(rec_by_h[h]["variables"])
        ]
        if qualified and len(qualified) < len(complete):
            print_horizon_table(f"Time-Horizon Comparison — Qualified Only (S/V >= {min_soft_pct:g}%)", qualified)
            if len(cfg_names) == 2:
                c0, c1 = cfg_names
                q_comm = [h for h in qualified if solved_within(by_hc[(h, c0)], limit_s) and solved_within(by_hc[(h, c1)], limit_s)]
                q_c0 = sum(float(by_hc[(h, c0)]["cpu_s"]) for h in q_comm)
                q_c1 = sum(float(by_hc[(h, c1)]["cpu_s"]) for h in q_comm)
                q_only0 = sum(1 for h in qualified if solved_within(by_hc[(h, c0)], limit_s) and not solved_within(by_hc[(h, c1)], limit_s))
                q_only1 = sum(1 for h in qualified if solved_within(by_hc[(h, c1)], limit_s) and not solved_within(by_hc[(h, c0)], limit_s))
                red = (1.0 - q_c1 / q_c0) * 100.0 if q_c0 > 0 else 0.0
                rat = q_c0 / q_c1 if q_c1 > 0 else 1.0
                print(f"  Qualified {limit_s}s Common CPU ({len(q_comm)} inst): {c0}={q_c0:.1f}s vs {c1}={q_c1:.1f}s "
                      f"({-red:+.1f}% CPU, {rat:.2f}x) | Unique: {c1}-only={q_only1}, {c0}-only={q_only0}")

    # Aggregate metrics (PAR-2, common solved CPU, instructions, RSS, unique solves)
    all_solved = [h for h in complete if all(by_hc[(h, c)]["status"] in ("OPT", "UNSAT") for c in cfg_names)]
    print(f"\n=== Aggregate Metrics (limit = {limit_s}s, common solved = {len(all_solved)}) ===")
    print(f"  {'Config':10s} | {'Solved':>9s} | {'PAR-2':>9s} | {'Common CPU':>11s} | {'Instr(T)':>9s} | {'MaxRSS':>8s} | {'MemOut':>6s}")
    print("  " + "-" * 78)
    for c in cfg_names:
        rs = [by_hc[(h, c)] for h in complete]
        sol = sum(1 for r in rs if r["status"] in ("OPT", "UNSAT"))
        par2 = sum(float(r["cpu_s"]) if r["status"] in ("OPT", "UNSAT") else 2.0 * limit_s for r in rs) / len(rs)
        csum = sum(float(by_hc[(h, c)]["cpu_s"]) for h in all_solved)
        tot_i = sum(int(r.get("instructions") or 0) for r in rs) / 1e12
        max_r = max((float(r["rss_mb"]) for r in rs), default=0.0)
        mo = sum(1 for r in rs if r["status"] == "MEMOUT")
        print(f"  {c:10s} | {sol:4d}/{len(complete):<4d} | {par2:8.2f}s | {csum:10.1f}s | {tot_i:9.2f} | {max_r:6.0f}MB | {mo:6d}")

    if len(cfg_names) == 2:
        c0, c1 = cfg_names
        only0 = [h for h in complete if by_hc[(h, c0)]["status"] in ("OPT", "UNSAT") and by_hc[(h, c1)]["status"] not in ("OPT", "UNSAT")]
        only1 = [h for h in complete if by_hc[(h, c1)]["status"] in ("OPT", "UNSAT") and by_hc[(h, c0)]["status"] not in ("OPT", "UNSAT")]
        print(f"  Unique solves: {c1}-only = {len(only1)}, {c0}-only = {len(only0)}")

    # Per-family breakdown
    by_fam = collections.defaultdict(list)
    for h in complete:
        by_fam[rec_by_h[h]["family"]].append(h)

    print(f"\n=== Per-Family Breakdown ({len(by_fam)} families) ===")
    fhdr = f"  {'Family':34s} {'N':>3s} | " + " | ".join(f"{c:>16s}" for c in cfg_names)
    if len(cfg_names) == 2:
        fhdr += f" | {'dSol':>4s} {'PAR2 ratio':>10s}"
    print(fhdr)
    print("  " + "-" * (len(fhdr) - 2))

    def fam_sort_key(kv):
        fam, hs = kv
        if len(cfg_names) == 2:
            s0 = sum(1 for h in hs if by_hc[(h, cfg_names[0])]["status"] in ("OPT", "UNSAT"))
            s1 = sum(1 for h in hs if by_hc[(h, cfg_names[1])]["status"] in ("OPT", "UNSAT"))
            p0 = sum(float(by_hc[(h, cfg_names[0])]["cpu_s"]) if by_hc[(h, cfg_names[0])]["status"] in ("OPT", "UNSAT") else 2.0 * limit_s for h in hs) / len(hs)
            p1 = sum(float(by_hc[(h, cfg_names[1])]["cpu_s"]) if by_hc[(h, cfg_names[1])]["status"] in ("OPT", "UNSAT") else 2.0 * limit_s for h in hs) / len(hs)
            return (-(s1 - s0), p1 / max(p0, 0.001), fam)
        return (-len(hs), fam)

    for fam, hs in sorted(by_fam.items(), key=fam_sort_key):
        cells = []
        par2s = []
        sols = []
        for c in cfg_names:
            rs = [by_hc[(h, c)] for h in hs]
            sol = sum(1 for r in rs if r["status"] in ("OPT", "UNSAT"))
            par2 = sum(float(r["cpu_s"]) if r["status"] in ("OPT", "UNSAT") else 2.0 * limit_s for r in rs) / len(rs)
            sols.append(sol)
            par2s.append(par2)
            cells.append(f"{sol:2d}/{len(hs):<2d} {par2:8.1f}s")
        line = f"  {fam[:34]:34s} {len(hs):3d} | " + " | ".join(f"{x:>16s}" for x in cells)
        if len(cfg_names) == 2:
            ratio = par2s[0] / max(par2s[1], 0.001)
            line += f" | {sols[1] - sols[0]:+4d} {ratio:9.2f}x"
        print(line)


# ---------------------------------------------------------------------------
# Main batch scheduler
# ---------------------------------------------------------------------------
def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--track", choices=["weighted", "unweighted"], required=True)
    ap.add_argument("--workers", type=int, default=6,
                    help="Concurrent solver processes (recommended: 6 on M4 Max 10P+4E)")
    ap.add_argument("--limit", type=int, default=3600,
                    help="Per-run CPU time limit in seconds (default: 3600)")
    ap.add_argument("--mem-mb", type=int, default=5120,
                    help="Per-process live RSS guard in MiB (default: 5120; 0 disables)")
    ap.add_argument("--max-instances", type=int, default=0,
                    help="Maximum number of new/incomplete instances to process in this session (0 = unlimited)")
    ap.add_argument("--indices", type=str, default="",
                    help="Comma-separated 1-based manifest indices to select (e.g. 592,599,560,585,312,342)")
    ap.add_argument("--stop-dispatch-hours", type=float, default=0.0,
                    help="Stop starting new instances after this many wall-clock hours; "
                         "in-flight jobs finish cleanly (e.g. 7.5 for an 8.5h overnight window)")
    ap.add_argument("--out", type=str, default="",
                    help="Override output CSV path")
    ap.add_argument("--raw-dir", type=str, default="",
                    help="Override raw log directory")
    ap.add_argument("--no-mirror-gated", action="store_true",
                    help="Run gated (S/V < -acdc-min-soft-pct) configs separately instead of mirroring plain")
    ap.add_argument("--plain-cache", type=str, default="",
                    help="Shared baseline plain (W)MaxCDCL cache CSV (default: solver/results/mse2026_<track>_<limit>s_plain_cache.csv)")
    ap.add_argument("--no-plain-cache", action="store_true",
                    help="Disable reading/writing the shared plain (W)MaxCDCL cache CSV")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--summary", action="store_true")
    args = ap.parse_args()

    spec = TRACK_SPECS[args.track]
    binary: Path = spec["binary"]
    configs: list[tuple[str, list[str]]] = spec["configs"]
    cfg_names = [c[0] for c in configs]

    manifest_path = RESULTS_DIR / f"mse2026_{args.track}_manifest.csv"
    csv_path = Path(args.out) if args.out else (RESULTS_DIR / f"mse2026_{args.track}_{args.limit}s.csv")
    raw_dir = Path(args.raw_dir) if args.raw_dir else (RESULTS_DIR / "raw" / f"mse2026_{args.track}_{args.limit}s")
    plain_cache_path: Path | None = None
    if not args.no_plain_cache and "plain" in cfg_names:
        plain_cache_path = (
            Path(args.plain_cache)
            if args.plain_cache
            else (RESULTS_DIR / f"mse2026_{args.track}_{args.limit}s_plain_cache.csv")
        )

    manifest = build_or_load_manifest(args.track, manifest_path)
    if args.indices.strip():
        by_idx = {int(rec["idx"]): rec for rec in manifest}
        selected: list[dict] = []
        seen_idx: set[int] = set()
        for tok in args.indices.split(","):
            tok = tok.strip()
            if not tok:
                continue
            try:
                idx_val = int(tok)
            except ValueError:
                sys.exit(f"Invalid --indices token (expected integer): {tok!r}")
            if idx_val not in by_idx:
                sys.exit(f"Index {idx_val} not found in manifest (valid: 1..{len(manifest)})")
            if idx_val not in seen_idx:
                seen_idx.add(idx_val)
                selected.append(by_idx[idx_val])
        if not selected:
            sys.exit("--indices specified but produced an empty selection")
        manifest = selected

    def config_min_soft_pct(flags: list[str]) -> float:
        for f in flags:
            s = f[1:] if f.startswith("--") else f
            if s.startswith("-acdc-min-soft-pct="):
                return float(s.split("=", 1)[1])
        return 0.0

    track_min_soft_pct = max(
        (config_min_soft_pct(flags) for cname, flags in configs if cname != "plain"),
        default=0.0,
    )

    if args.summary:
        print_summary(manifest, csv_path, cfg_names, args.limit, track_min_soft_pct)
        return 0

    if not binary.exists():
        sys.exit(f"Binary not found: {binary}")

    # Load completed (hash, config) pairs for resumability and live paired comparison
    done: set[tuple[str, str]] = set()
    cached_rows: dict[tuple[str, str], dict] = {}
    session_rows: dict[tuple[str, str], dict] = {}
    shown_cached: set[tuple[str, str]] = set()
    opts_seen: dict[str, dict[str, str]] = collections.defaultdict(dict)
    if csv_path.exists():
        with open(csv_path, newline="") as f:
            for r in csv.DictReader(f):
                key = (r["hash"], r["config"])
                done.add(key)
                cached_rows[key] = r
                if r["status"] == "OPT" and r["optimum"] != "":
                    opts_seen[r["hash"]][r["config"]] = r["optimum"]
                elif r["status"] == "UNSAT":
                    opts_seen[r["hash"]][r["config"]] = "UNSAT"

    # Load shared plain (W)MaxCDCL baseline cache (reusable across ACDC revisions/CSVs at the same limit)
    VALID_CACHE_STATUSES = {"OPT", "UNSAT", "TO", "MEMOUT"}
    plain_cache: dict[str, dict] = {}
    if plain_cache_path is not None and plain_cache_path.exists():
        with open(plain_cache_path, newline="") as f:
            for r in csv.DictReader(f):
                if (
                    r.get("config") == "plain"
                    and str(r.get("limit_s", "")).strip() == str(args.limit)
                    and r.get("status") in VALID_CACHE_STATUSES
                ):
                    plain_cache[r["hash"]] = r

    # Backfill cache in memory from any valid plain rows already in csv_path
    plain_cache_backfill: list[dict] = []
    for (h, cname), r in cached_rows.items():
        if (
            cname == "plain"
            and h not in plain_cache
            and str(r.get("limit_s", "")).strip() == str(args.limit)
            and r.get("status") in VALID_CACHE_STATUSES
        ):
            plain_cache[h] = r
            plain_cache_backfill.append(r)

    def is_soft_gated(rec: dict, min_pct: float) -> bool:
        v = int(rec["variables"])
        s = int(rec["s_clauses"])
        return min_pct > 0.0 and v > 0 and 100.0 * s < min_pct * v

    gated_cfg_pct: dict[str, float] = {}
    if "plain" in cfg_names and not args.no_mirror_gated:
        for cname, flags in configs:
            if cname != "plain":
                pct = config_min_soft_pct(flags)
                if pct > 0.0:
                    gated_cfg_pct[cname] = pct

    pending_insts = []
    immediate_plain_imports: list[tuple[dict, dict]] = []
    immediate_mirrors: list[tuple[dict, str]] = []
    mirror_after_plain: dict[str, list[str]] = collections.defaultdict(list)
    for rec in manifest:
        h = rec["hash"]
        rem = []
        plain_will_exist = (h, "plain") in done
        if not plain_will_exist and h in plain_cache:
            immediate_plain_imports.append((rec, plain_cache[h]))
            plain_will_exist = True
        for cname, flags in configs:
            if (h, cname) in done:
                continue
            if cname == "plain" and plain_will_exist:
                continue
            pct = gated_cfg_pct.get(cname, 0.0)
            if pct > 0.0 and is_soft_gated(rec, pct):
                if plain_will_exist:
                    immediate_mirrors.append((rec, cname))
                else:
                    mirror_after_plain[h].append(cname)
                continue
            rem.append((cname, flags))
        if rem:
            pending_insts.append((rec, rem))

    if args.max_instances > 0:
        pending_insts = pending_insts[: args.max_instances]
        kept_hashes = {rec["hash"] for rec, _ in pending_insts}
        mirror_after_plain = {h: cs for h, cs in mirror_after_plain.items() if h in kept_hashes}
        immediate_plain_imports = [(rec, r) for rec, r in immediate_plain_imports if rec["hash"] in kept_hashes]
        immediate_mirrors = [
            (rec, c) for rec, c in immediate_mirrors
            if rec["hash"] in kept_hashes or (rec["hash"], "plain") in done
        ]

    index = ArchiveIndex()
    missing = [rec["hash"] for rec, _ in pending_insts if not index.has(rec["hash"])]
    if missing:
        sys.exit(f"Missing {len(missing)} instances from {COLLECTION_DIR}: {missing[:5]}")

    pending_runs = sum(len(rem) for _, rem in pending_insts)
    mirrored_runs = len(immediate_mirrors) + sum(len(cs) for cs in mirror_after_plain.values())

    if args.dry_run:
        fams = collections.Counter(rec["family"] for rec in manifest)
        next_fams = collections.Counter(rec["family"] for rec, _ in pending_insts[:75])
        done_in_sel = sum(1 for rec in manifest for cname, _ in configs if (rec["hash"], cname) in done)
        print(f"Track      : {spec['track_name']} ({len(manifest)} instances, {len(fams)} families)")
        print(f"Binary     : {binary}")
        print(f"Configs    : {cfg_names}")
        print(f"CSV        : {csv_path}")
        if plain_cache_path is not None:
            print(f"PlainCache : {plain_cache_path} ({len(plain_cache)} cached, "
                  f"{len(immediate_plain_imports)} to import, {len(plain_cache_backfill)} to backfill)")
        print(f"Raw logs   : {raw_dir}")
        print(f"Limits     : {args.limit}s CPU, {args.mem_mb} MiB RSS guard, {args.workers} workers")
        print(f"Status     : {done_in_sel}/{len(manifest) * len(configs)} runs done, "
              f"{len(pending_insts)} instances pending ({pending_runs} solver runs + "
              f"{len(immediate_plain_imports)} plain cache imports + {mirrored_runs} gated mirrors)")
        if len(manifest) <= 20:
            for rec in manifest:
                print(f"  idx={int(rec['idx']):3d} | {rec['family']:28s} | {rec['hash'][:10]} | {rec['submitted_as']}")
        else:
            print(f"First 75 pending cover {len(next_fams)}/{len(fams)} families.")
        return 0

    if not pending_insts and not immediate_mirrors and not immediate_plain_imports:
        print("All instances in this selection are already completed!")
        print_summary(manifest, csv_path, cfg_names, args.limit, track_min_soft_pct)
        return 0

    tmp_dir = Path(tempfile.mkdtemp(prefix=f"mse2026_{args.track}_"))
    atexit.register(lambda: shutil.rmtree(tmp_dir, ignore_errors=True))

    csv_path.parent.mkdir(parents=True, exist_ok=True)
    raw_dir.mkdir(parents=True, exist_ok=True)
    write_header = not csv_path.exists() or csv_path.stat().st_size == 0
    csv_fh = open(csv_path, "a", newline="")
    writer = csv.DictWriter(csv_fh, fieldnames=CSV_FIELDS)
    if write_header:
        writer.writeheader()
        csv_fh.flush()

    plain_cache_fh = None
    plain_cache_writer = None
    if plain_cache_path is not None:
        plain_cache_path.parent.mkdir(parents=True, exist_ok=True)
        pc_write_header = not plain_cache_path.exists() or plain_cache_path.stat().st_size == 0
        plain_cache_fh = open(plain_cache_path, "a", newline="")
        plain_cache_writer = csv.DictWriter(plain_cache_fh, fieldnames=CSV_FIELDS)
        if pc_write_header:
            plain_cache_writer.writeheader()
            plain_cache_fh.flush()
        for brow in plain_cache_backfill:
            plain_cache_writer.writerow(brow)
        if plain_cache_backfill:
            plain_cache_fh.flush()

    for rec, prow in immediate_plain_imports:
        h = rec["hash"]
        irow = dict(prow, idx=rec["idx"], family=rec["family"], submitted_as=rec["submitted_as"])
        writer.writerow(irow)
        csv_fh.flush()
        done.add((h, "plain"))
        cached_rows[(h, "plain")] = irow
        if irow["status"] == "OPT" and irow["optimum"] != "":
            opts_seen[h]["plain"] = irow["optimum"]
        elif irow["status"] == "UNSAT":
            opts_seen[h]["plain"] = "UNSAT"
        print(
            f"[pcache |      ] idx={int(rec['idx']):3d} "
            f"{rec['family'][:20]:20s} {h[:8]} {'plain':8s} "
            f"{irow['status']:6s} cpu={float(irow['cpu_s']):7.2f}s <- plain_cache",
            flush=True,
        )

    for rec, mc in immediate_mirrors:
        h = rec["hash"]
        mrow = dict(cached_rows[(h, "plain")], config=mc)
        writer.writerow(mrow)
        csv_fh.flush()
        done.add((h, mc))
        cached_rows[(h, mc)] = mrow
        pct = 100.0 * int(rec["s_clauses"]) / int(rec["variables"])
        print(
            f"[mirror |      ] idx={int(rec['idx']):3d} "
            f"{rec['family'][:20]:20s} {h[:8]} {mc:8s} "
            f"<- cached plain (S/V={pct:.3f}% < {gated_cfg_pct[mc]:g}%)",
            flush=True,
        )

    lock = threading.Lock()
    stop_event = threading.Event()
    t_session = time.monotonic()
    completed_runs = 0

    def handle_sigint(signum, frame):
        if not stop_event.is_set():
            print("\n[signal] Stopping dispatch of new instances; finishing active runs cleanly (Ctrl+C again to kill active runs)...", flush=True)
            stop_event.set()
        else:
            print("\n[signal] Killing all active solver processes...", flush=True)
            _kill_all_active_pgids()
            os._exit(130)

    signal.signal(signal.SIGINT, handle_sigint)
    signal.signal(signal.SIGTERM, handle_sigint)

    # Track per-instance temp file refcounts so we decompress once per instance and unlink right after.
    mat_lock = threading.Lock()
    mat_state: dict[str, list] = {}  # hash -> [path, unlink_bool, remaining_uses]

    def release_materialized(h: str) -> None:
        with mat_lock:
            st = mat_state.get(h)
            if not st:
                return
            st[2] -= 1
            if st[2] <= 0:
                path, should_unlink, _ = mat_state.pop(h)
                if should_unlink:
                    try:
                        path.unlink(missing_ok=True)
                    except OSError:
                        pass

    def worker_job(rec: dict, cname: str, flags: list[str], wcnf_path: Path) -> dict:
        h = rec["hash"]
        log_path = raw_dir / f"{int(rec['idx']):04d}_{h[:10]}.{cname}.log"
        try:
            row = run_one(binary, flags, wcnf_path, log_path, args.limit, args.mem_mb, rec, cname)
        finally:
            release_materialized(h)

        nonlocal completed_runs
        with lock:
            writer.writerow(row)
            csv_fh.flush()
            completed_runs += 1
            session_rows[(h, cname)] = row
            # Live cross-check against paired arm
            val = row["optimum"] if row["status"] == "OPT" else ("UNSAT" if row["status"] == "UNSAT" else "")
            mismatch_msg = ""
            if val:
                prev = opts_seen[h]
                for oc, ov in prev.items():
                    if ov != val:
                        mismatch_msg = f" !!! ARM_MISMATCH({oc}={ov} vs {cname}={val})"
                prev[cname] = val
            if row["opt_check"].startswith("META_MISMATCH"):
                mismatch_msg += f" !!! {row['opt_check']}"

            # Display any cached paired arm right above this result for real-time comparison.
            cmp_msg = ""
            for oc in cfg_names:
                if oc == cname:
                    continue
                okey = (h, oc)
                orow = cached_rows.get(okey) or session_rows.get(okey)
                if not orow:
                    continue
                if okey in cached_rows and okey not in shown_cached:
                    shown_cached.add(okey)
                    ocpu = float(orow["cpu_s"])
                    owall = float(orow["wall_s"])
                    orss = float(orow["rss_mb"])
                    oconfl = int(orow["conflicts"]) if str(orow.get("conflicts", "")).isdigit() else 0
                    olz = int(orow["lazy_confl"]) if str(orow.get("lazy_confl", "")).isdigit() else 0
                    print(
                        f"[cached |      ] idx={int(rec['idx']):3d} "
                        f"{rec['family'][:20]:20s} {h[:8]} {oc:8s} "
                        f"{orow['status']:6s} cpu={ocpu:7.2f}s wall={owall:7.2f}s "
                        f"rss={orss:6.1f}MB confl={oconfl:8d} lz={olz:5d}",
                        flush=True,
                    )
                ocpu = float(orow["cpu_s"])
                rcpu = float(row["cpu_s"])
                if row["status"] in ("OPT", "UNSAT") and orow["status"] in ("OPT", "UNSAT") and rcpu > 0:
                    cmp_msg = f" | vs {oc}: {orow['status']} {ocpu:.2f}s ({ocpu / rcpu:.2f}x)"
                else:
                    cmp_msg = f" | vs {oc}: {orow['status']} {ocpu:.2f}s"

            elapsed_h = (time.monotonic() - t_session) / 3600.0
            print(
                f"[{elapsed_h:5.2f}h | #{completed_runs:4d}] idx={int(rec['idx']):3d} "
                f"{rec['family'][:20]:20s} {h[:8]} {cname:8s} "
                f"{row['status']:6s} cpu={float(row['cpu_s']):7.2f}s wall={float(row['wall_s']):7.2f}s "
                f"rss={float(row['rss_mb']):6.1f}MB confl={row['conflicts']:8d} "
                f"lz={row['lazy_confl']:5d}{cmp_msg}{mismatch_msg}",
                flush=True,
            )
            if cname == "plain":
                if (
                    plain_cache_writer is not None
                    and row["status"] in VALID_CACHE_STATUSES
                    and h not in plain_cache
                ):
                    plain_cache_writer.writerow(row)
                    plain_cache_fh.flush()
                    plain_cache[h] = row
                for mc in mirror_after_plain.get(h, ()):
                    mrow = dict(row, config=mc)
                    writer.writerow(mrow)
                    csv_fh.flush()
                    session_rows[(h, mc)] = mrow
                    pct = 100.0 * int(rec["s_clauses"]) / int(rec["variables"])
                    print(
                        f"[mirror |      ] idx={int(rec['idx']):3d} "
                        f"{rec['family'][:20]:20s} {h[:8]} {mc:8s} "
                        f"<- plain (S/V={pct:.3f}% < {gated_cfg_pct[mc]:g}%)",
                        flush=True,
                    )
        return row

    print(
        f"Starting {spec['track_name']}: {len(pending_insts)} pending instances "
        f"({pending_runs} solver runs + {len(mirror_after_plain)} deferred gated mirrors), "
        f"workers={args.workers}, limit={args.limit}s, mem={args.mem_mb}MiB, "
        f"stop_dispatch={args.stop_dispatch_hours}h",
        flush=True,
    )

    # Bounded paired dispatcher: keeps workers busy without decompressing ahead of time,
    # and stops dispatching new instances once stop_dispatch_hours is reached.
    in_flight: set[concurrent.futures.Future] = set()
    next_idx = 0
    stop_limit_s = args.stop_dispatch_hours * 3600.0 if args.stop_dispatch_hours > 0 else 0.0

    with concurrent.futures.ThreadPoolExecutor(max_workers=args.workers) as ex:
        while next_idx < len(pending_insts) or in_flight:
            # Reap completed futures
            done_futs = {f for f in in_flight if f.done()}
            for f in done_futs:
                in_flight.remove(f)
                f.result()  # surface any unexpected exception

            # Decide whether we can dispatch another instance's paired jobs
            elapsed = time.monotonic() - t_session
            can_dispatch = (
                next_idx < len(pending_insts)
                and not stop_event.is_set()
                and (stop_limit_s <= 0.0 or elapsed < stop_limit_s)
            )
            # Only materialize a new instance when we have capacity (keep <= workers + 1 queued)
            while can_dispatch and len(in_flight) < args.workers:
                rec, rem_cfgs = pending_insts[next_idx]
                next_idx += 1
                h = rec["hash"]
                wcnf_path, should_unlink = index.materialize(h, tmp_dir)
                with mat_lock:
                    mat_state[h] = [wcnf_path, should_unlink, len(rem_cfgs)]
                for cname, flags in rem_cfgs:
                    in_flight.add(ex.submit(worker_job, rec, cname, flags, wcnf_path))
                elapsed = time.monotonic() - t_session
                can_dispatch = (
                    next_idx < len(pending_insts)
                    and not stop_event.is_set()
                    and (stop_limit_s <= 0.0 or elapsed < stop_limit_s)
                )

            if not in_flight:
                break
            concurrent.futures.wait(in_flight, timeout=1.0, return_when=concurrent.futures.FIRST_COMPLETED)

    csv_fh.close()
    if plain_cache_fh is not None:
        plain_cache_fh.close()
    shutil.rmtree(tmp_dir, ignore_errors=True)
    print_summary(manifest, csv_path, cfg_names, args.limit, track_min_soft_pct)
    return 0


if __name__ == "__main__":
    sys.exit(main())
