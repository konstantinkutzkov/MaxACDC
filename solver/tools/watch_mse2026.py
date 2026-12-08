#!/usr/bin/env python3
"""Live progress & summary monitor for MSE 2026 Exact runs (unweighted or weighted).

Examples:
  # One-shot snapshot of the live 3600s unweighted run (default):
  python3 solver/tools/watch_mse2026.py

  # Live view of ONLY the active solver workers (LB, o, opt, phase, confl, paired arm):
  python3 solver/tools/watch_mse2026.py --live --interval 15

  # Auto-refresh compact dashboard every 60 seconds:
  python3 solver/tools/watch_mse2026.py --interval 60 --compact

  # Inspect another CSV or the weighted track:
  python3 solver/tools/watch_mse2026.py --track weighted --out solver/results/mse2026_weighted_3600s_v3.csv
"""

from __future__ import annotations

import argparse
import contextlib
import csv
import datetime as dt
import io
import os
import re
import subprocess
import sys
import time
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import run_mse2026 as rm


def fmt_time(sec: float) -> str:
    if sec < 60:
        return f"{sec:6.1f}s"
    if sec < 3600:
        return f"{sec / 60.0:6.1f}m"
    return f"{sec / 3600.0:6.2f}h"


def parse_live_log(log_path: Path) -> dict:
    """Parse live solver log for current LB, best o, search phase, conflicts, and log age."""
    info = {
        "stage": "starting",
        "lb": "-",
        "o": "-",
        "confl": "-",
        "age": "-",
    }
    if not log_path.exists():
        return info
    try:
        st = log_path.stat()
        age_s = max(0.0, time.time() - st.st_mtime)
        info["age"] = f"{age_s:.0f}s" if age_s < 120 else f"{age_s / 60.0:.1f}m"
        # Read up to last 512 KiB (or whole file if smaller) to stay instant on huge logs
        with open(log_path, "rb") as f:
            if st.st_size > 512 * 1024:
                f.seek(st.st_size - 512 * 1024)
            text = f.read().decode("utf-8", errors="replace")
    except Exception:
        return info

    stage = "prep"
    lb = "-"
    best_o = "-"
    last_confl = -1
    phase_confl_since_ub = 0
    for line in text.splitlines():
        if line.startswith("c prep ") or line.startswith("c starting search"):
            if stage == "prep":
                stage = "init"
        elif line.startswith("o "):
            tok = line[2:].strip().split()
            if tok and tok[0].lstrip("-").isdigit():
                best_o = tok[0]
        elif line.startswith("c LB "):
            tok = line[5:].strip().split()
            if tok and tok[0].lstrip("-").isdigit():
                lb = tok[0]
        elif line.startswith("c UB="):
            m = re.search(r"(?:confls|cnfls)=(\d+)", line)
            if m:
                last_confl = int(m.group(1))
                phase_confl_since_ub = 0
            if stage in ("prep", "init"):
                stage = "search"
        elif line.startswith("c LRB phase ") or line.startswith("c VSIDS phase "):
            m = re.match(r"c (LRB|VSIDS) phase (\d+): conflicts (\d+)", line)
            if m:
                stage = f"{m.group(1)}-{m.group(2)}"
                phase_confl_since_ub += int(m.group(3))
        elif line.startswith("c confl "):
            m = re.match(r"c confl (\d+),", line)
            if m:
                last_confl = max(last_confl, int(m.group(1)))
                phase_confl_since_ub = 0
        elif line.startswith("s "):
            stage = line[2:].strip()[:10]

    info["stage"] = stage
    info["lb"] = lb
    info["o"] = best_o
    if last_confl >= 0:
        est = last_confl + phase_confl_since_ub
        info["confl"] = f"~{est // 1000}k" if (phase_confl_since_ub > 0 and est >= 1000) else (
            f"{est // 1000}k" if est >= 10000 else str(est)
        )
    elif phase_confl_since_ub > 0:
        info["confl"] = f"~{phase_confl_since_ub // 1000}k" if phase_confl_since_ub >= 1000 else f"~{phase_confl_since_ub}"
    return info


def get_active_workers(binary_name: str, by_hash: dict[str, dict], acdc_cfg: str) -> tuple[list[int], list[dict]]:
    """Return (runner_pids, worker_dicts) by inspecting live processes via `ps`."""
    runner_pids: list[int] = []
    workers: list[dict] = []
    try:
        out = subprocess.check_output(
            ["ps", "-eo", "pid=,rss=,time=,args="],
            text=True,
            stderr=subprocess.DEVNULL,
        )
    except Exception:
        return runner_pids, workers

    for line in out.splitlines():
        line = line.strip()
        if not line:
            continue
        parts = line.split(None, 3)
        if len(parts) < 4:
            continue
        pid_s, rss_kb_s, cputime, cmd = parts
        try:
            pid = int(pid_s)
            rss_mb = int(rss_kb_s) / 1024.0
        except ValueError:
            continue
        if "run_mse2026.py" in cmd and "watch_mse2026.py" not in cmd and pid != os.getpid():
            runner_pids.append(pid)
        if binary_name in cmd and "/usr/bin/time" not in cmd:
            m_hash = re.search(r"([0-9a-f]{32})\.wcnf", cmd)
            h = m_hash.group(1) if m_hash else ""
            rec = by_hash.get(h)
            cfg = acdc_cfg if ("-acdc-lazy" in cmd or "-acdc-encode" in cmd) else "plain"
            opt_s = ""
            if rec:
                if rec.get("optimal_cost"):
                    opt_s = rec["optimal_cost"]
                elif rec.get("best_known_cost"):
                    opt_s = "~" + rec["best_known_cost"]
            workers.append({
                "pid": pid,
                "rss_mb": rss_mb,
                "cputime": cputime,
                "cfg": cfg,
                "idx": int(rec["idx"]) if rec else -1,
                "family": rec["family"] if rec else "?",
                "sv_pct": (100.0 * int(rec["s_clauses"]) / int(rec["variables"]))
                          if rec and int(rec["variables"]) > 0 else 0.0,
                "hash": h[:10] if h else "?",
                "opt": opt_s or "-",
            })
    workers.sort(key=lambda w: (w["idx"], w["cfg"]))
    return runner_pids, workers


def load_paired_rows(csv_path: Path, cfg_names: list[str]) -> tuple[list[dict], dict[int, dict[str, dict]], list[int]]:
    """Return (all_rows, by_idx[idx][cfg]=row, completion_order_of_paired_idxs)."""
    if not csv_path.exists():
        return [], {}, []
    all_rows: list[dict] = []
    by_idx: dict[int, dict[str, dict]] = {}
    paired_order: list[int] = []
    seen_paired: set[int] = set()
    with open(csv_path, newline="") as f:
        for r in csv.DictReader(f):
            all_rows.append(r)
            idx = int(r["idx"])
            by_idx.setdefault(idx, {})[r["config"]] = r
            if idx not in seen_paired and all(c in by_idx[idx] for c in cfg_names):
                seen_paired.add(idx)
                paired_order.append(idx)
    return all_rows, by_idx, paired_order


def render_snapshot(args: argparse.Namespace) -> None:
    spec = rm.TRACK_SPECS[args.track]
    binary: Path = spec["binary"]
    configs = spec["configs"]
    cfg_names = [c[0] for c in configs]
    acdc_cfg = cfg_names[1]

    manifest_path = rm.RESULTS_DIR / f"mse2026_{args.track}_manifest.csv"
    csv_override = args.out or args.csv
    csv_path = Path(csv_override) if csv_override else (rm.RESULTS_DIR / f"mse2026_{args.track}_{args.limit}s.csv")
    raw_dir = Path(args.raw_dir) if args.raw_dir else (rm.RESULTS_DIR / "raw" / f"mse2026_{args.track}_{args.limit}s")
    manifest = rm.build_or_load_manifest(args.track, manifest_path)
    by_idx_man = {int(r["idx"]): r for r in manifest}
    by_hash = {r["hash"]: r for r in manifest}

    track_min_soft_pct = 0.0
    for cname, flags in configs:
        if cname == "plain":
            continue
        for fl in flags:
            if fl.startswith("-acdc-min-soft-pct="):
                track_min_soft_pct = max(track_min_soft_pct, float(fl.split("=", 1)[1]))

    all_rows, by_idx, paired_order = load_paired_rows(csv_path, cfg_names)

    now = dt.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    print("=" * 116)
    print(f"MSE 2026 Progress Monitor | track={args.track} | limit={args.limit}s | {now}")
    print(f"CSV: {csv_path}")
    print("=" * 116)

    # 1. Live processes + per-run log progress
    runner_pids, workers = get_active_workers(binary.name, by_hash, acdc_cfg)
    runner_str = ", ".join(str(p) for p in runner_pids) if runner_pids else "NOT RUNNING"
    print(f"Runner PID(s): {runner_str} | Active {binary.name} workers: {len(workers)}")
    if workers:
        print(
            f"  {'Idx':>3s} | {'Family':<22s} | {'Cfg':<8s} | {'CPU':>8s} | {'RSS':>7s} | "
            f"{'Stage':<8s} | {'LB':>7s} | {'Best o':>7s} | {'Opt':>7s} | {'Confl':>7s} | {'LogAge':>6s} | Pair"
        )
        print("  " + "-" * 114)
        for w in workers:
            log_path = raw_dir / f"{w['idx']:04d}_{w['hash']}.{w['cfg']}.log"
            li = parse_live_log(log_path)
            other_cfg = acdc_cfg if w["cfg"] == "plain" else "plain"
            pair_str = ""
            if w["idx"] in by_idx and other_cfg in by_idx[w["idx"]]:
                orow = by_idx[w["idx"]][other_cfg]
                pair_str = f"{other_cfg}:{orow['status']} {float(orow['cpu_s']):.0f}s"
            elif track_min_soft_pct > 0 and w["sv_pct"] < track_min_soft_pct:
                pair_str = f"[gated {w['sv_pct']:.2f}%]"
            print(
                f"  {w['idx']:3d} | {w['family'][:22]:<22s} | {w['cfg']:<8s} | {w['cputime']:>8s} | "
                f"{w['rss_mb']:6.0f}M | {li['stage']:<8s} | {li['lb']:>7s} | {li['o']:>7s} | "
                f"{w['opt']:>7s} | {li['confl']:>7s} | {li['age']:>6s} | {pair_str}"
            )

    if args.live:
        return

    # 2. Load CSV summary
    if not all_rows:
        print(f"\nNo completed runs yet in {csv_path}.")
        return

    n_total = len(manifest)
    n_paired = len(paired_order)
    pct = 100.0 * n_paired / n_total if n_total else 0.0
    total_cpu_h = sum(float(r["cpu_s"]) for r in all_rows) / 3600.0
    in_progress_single = sum(1 for d in by_idx.values() if len(d) == 1)
    bar_w = 32
    filled = int(round(bar_w * n_paired / n_total)) if n_total else 0
    bar = "#" * filled + "-" * (bar_w - filled)
    print(
        f"\nProgress: [{bar}] {n_paired}/{n_total} ({pct:5.1f}%) paired "
        f"| {in_progress_single} half-done | {len(all_rows)} rows | {total_cpu_h:.2f} CPU-h logged"
    )

    # 3. Built-in horizon summary tables (All + Qualified Only)
    if args.compact:
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rm.print_summary(manifest, csv_path, cfg_names, args.limit, track_min_soft_pct)
        text = buf.getvalue()
        cut = text.find("\n=== Per-Family Breakdown")
        print(text[:cut] if cut >= 0 else text, end="")
    else:
        rm.print_summary(manifest, csv_path, cfg_names, args.limit, track_min_soft_pct)

    # 4. Recent completed pairs
    if args.recent > 0 and paired_order:
        print(f"\n=== Last {min(args.recent, len(paired_order))} Completed Pairs ===")
        print(
            f"{'Idx':>4s} | {'Family':<26s} | {'S/V':>6s} | "
            f"{'plain':>12s} | {acdc_cfg:>12s} | {'Delta':>9s} | {'lzConfl':>7s}"
        )
        print("-" * 94)
        for idx in paired_order[-args.recent:]:
            rp = by_idx[idx]["plain"]
            ra = by_idx[idx][acdc_cfg]
            mrec = by_idx_man[idx]
            sv = 100.0 * int(mrec["s_clauses"]) / int(mrec["variables"]) if int(mrec["variables"]) > 0 else 0.0
            cp, ca = float(rp["cpu_s"]), float(ra["cpu_s"])
            sp, sa = rp["status"], ra["status"]
            dp = ca - cp
            p_str = f"{sp} {cp:6.1f}s"
            a_str = f"{sa} {ca:6.1f}s"
            tag = " [mir]" if (track_min_soft_pct > 0 and sv < track_min_soft_pct and abs(dp) < 1e-6) else f"{dp:+8.1f}s"
            lz = int(ra.get("lazy_confl") or 0) + int(ra.get("lk_confl") or 0)
            print(
                f"{idx:4d} | {mrec['family'][:26]:<26s} | {sv:5.1f}% | "
                f"{p_str:>12s} | {a_str:>12s} | {tag:>9s} | {lz:7d}"
            )

    # 5. Biggest wins and losses on qualified instances (where at least one arm solved)
    if args.top > 0 and paired_order:
        diffs = []
        for idx in paired_order:
            mrec = by_idx_man[idx]
            sv = 100.0 * int(mrec["s_clauses"]) / int(mrec["variables"]) if int(mrec["variables"]) > 0 else 0.0
            if track_min_soft_pct > 0 and sv < track_min_soft_pct:
                continue
            rp = by_idx[idx]["plain"]
            ra = by_idx[idx][acdc_cfg]
            sp, sa = rp["status"], ra["status"]
            p_sol = sp in ("OPT", "UNSAT")
            a_sol = sa in ("OPT", "UNSAT")
            if not (p_sol or a_sol):
                continue
            cp = float(rp["cpu_s"]) if p_sol else float(args.limit)
            ca = float(ra["cpu_s"]) if a_sol else float(args.limit)
            diffs.append((cp - ca, idx, mrec["family"], sp, float(rp["cpu_s"]), sa, float(ra["cpu_s"])))

        wins = [d for d in sorted(diffs, reverse=True) if d[0] >= 1.0][: args.top]
        losses = [d for d in sorted(diffs) if d[0] <= -1.0][: args.top]

        if wins:
            print(f"\n=== Top {len(wins)} Qualified Wins ({acdc_cfg} faster than plain) ===")
            for gain, idx, fam, sp, cp, sa, ca in wins:
                ratio = f"{cp / ca:5.2f}x" if ca > 0.01 else "  inf"
                uniq = " *UNIQUE*" if sp not in ("OPT", "UNSAT") else ""
                print(f"  idx={idx:3d} {fam[:28]:<28s} plain={sp:3s} {cp:7.1f}s -> {acdc_cfg}={sa:3s} {ca:7.1f}s  ({-gain:+8.1f}s, {ratio}){uniq}")

        if losses:
            print(f"\n=== Top {len(losses)} Qualified Losses ({acdc_cfg} slower than plain) ===")
            for gain, idx, fam, sp, cp, sa, ca in losses:
                ratio = f"{ca / cp:5.2f}x" if cp > 0.01 else "  inf"
                uniq = " *UNIQUE LOSS*" if sa not in ("OPT", "UNSAT") else ""
                print(f"  idx={idx:3d} {fam[:28]:<28s} plain={sp:3s} {cp:7.1f}s -> {acdc_cfg}={sa:3s} {ca:7.1f}s  ({-gain:+8.1f}s, {ratio} slower){uniq}")


def main() -> int:
    ap = argparse.ArgumentParser(description="Live progress & summary monitor for MSE 2026 Exact runs.")
    ap.add_argument("--track", choices=["unweighted", "weighted"], default="unweighted")
    ap.add_argument("--limit", type=int, default=3600)
    ap.add_argument("--out", type=str, default="", help="CSV path (default: solver/results/mse2026_<track>_<limit>s.csv)")
    ap.add_argument("--csv", type=str, default="", help="Alias for --out")
    ap.add_argument("--raw-dir", type=str, default="", help="Raw log directory (default: solver/results/raw/mse2026_<track>_<limit>s)")
    ap.add_argument("--interval", type=int, default=0, help="Refresh interval in seconds (0 = one-shot)")
    ap.add_argument("--recent", type=int, default=10, help="Number of recent completed pairs to show")
    ap.add_argument("--top", type=int, default=8, help="Number of top qualified wins/losses to show")
    ap.add_argument("--compact", action="store_true", help="Omit the per-family table to fit one screen")
    ap.add_argument("--live", action="store_true", help="Show only the live active worker progress table")
    args = ap.parse_args()

    try:
        while True:
            if args.interval > 0:
                sys.stdout.write("\033[2J\033[H")
                sys.stdout.flush()
            render_snapshot(args)
            if args.interval <= 0:
                break
            print(f"\n[Refreshing every {args.interval}s — press Ctrl-C to stop]")
            time.sleep(args.interval)
    except KeyboardInterrupt:
        print()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
