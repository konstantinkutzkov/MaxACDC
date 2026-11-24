#!/usr/bin/env python3
"""C51 (24 Nov): where the memory goes on the file with the largest peak, MaxCDCL against MaxACDC.

    python3 -I tools/analysis/c51_memory.py run --hash 5519da [--limit 120] [--configs maxcdcl,maxacdc]
    python3 -I tools/analysis/c51_memory.py report

The user, 24 Nov: "we must first understand if we created the memory issue or it is a special case in MaxCDCL". The
encoder check's largest peak among the 107 instances (results/c51_switch_enccheck.csv) is 15.1 GB on a 217 MiB
exploit-synthesis file (hash 5519da...; 12.4 and 12.7 GB with the two earlier versions), and no (W)MaxCDCL peak on these
files was ever measured. One run per configuration on the file, one at a time, 120 s of CPU and seed 1, as the encoder
check:
  maxcdcl  the original MaxCDCL 2026 (external/maxcdcl-2026/src/MaxCDCL2026/bin/maxcdcl, built here on 5 Nov);
  maxacdc  MaxACDC's release build with the default switches (c35_enccheck.DEFAULT); it logs the process's memory when
           the encoder starts and when it ends (c acdc-mem lines, core/AcdcEncode.cc encMemLine).
Every half second the resident memory of the run's processes is sampled (ps), and the output lines that mark a stage
(the encoder's memory lines and summary, o and LB lines, the end) are stamped with the seconds since the start. The peak
is /usr/bin/time's maximum resident set size. A run whose processes hold more than GUARD_MIB is stopped. Rows go to
results/c51_memory.csv, timelines and outputs to results/raw/c51_memory/.
"""
import argparse
import csv
import os
import re
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c35_enccheck as E  # noqa: E402
import c49_enccheck as B  # noqa: E402

RES = D.RES
RAW = RES / "raw" / "c51_memory"
OUT = RES / "c51_memory.csv"
TMP = B.TMP.parent / "c51_memory_tmp"
CONFIGS = {
    "maxcdcl": (D.SOLVER / "external" / "maxcdcl-2026" / "src" / "MaxCDCL2026" / "bin" / "maxcdcl", []),
    "maxacdc": (D.SOLVER / "maxacdc" / "code" / "simp" / "maxacdc_release", E.DEFAULT),
}
GUARD_MIB = 28000
STAGE = re.compile(r"^(c acdc-mem |c acdc-encode \{|o |c LB |c \*\*\* INTERRUPTED|s )")
FIELDS = ["hash", "family", "kind", "text_mib", "config", "binary_sha", "limit", "exit_code", "status", "user", "real",
          "peak_mib", "sampled_peak_mib", "enc_start_s", "enc_start_rss", "enc_end_s", "enc_end_rss", "enc_end_peak",
          "first_o_s", "o_lines", "guard"]


def group_rss_mib(pgid):
    out = subprocess.run(["ps", "-ax", "-o", "pgid=,rss="], capture_output=True, text=True).stdout
    return sum(int(r) for g, r in (ln.split() for ln in out.splitlines() if ln.strip()) if int(g) == pgid) / 1024.0


def run_one(name, path, limit, stem):
    binary, flags = CONFIGS[name]
    cmd = ["/usr/bin/time", "-l", str(binary)] + flags + ["-rnd-seed=1", f"-cpu-lim={limit}", str(path)]
    t0 = time.monotonic()
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace",
                            start_new_session=True, bufsize=1)
    stamped, out_lines, err = [], [], []

    def read_out():
        for ln in proc.stdout:
            out_lines.append(ln)
            if STAGE.match(ln):
                stamped.append((time.monotonic() - t0, ln.rstrip("\n")))

    def read_err():
        err.append(proc.stderr.read())

    th = [threading.Thread(target=read_out, daemon=True), threading.Thread(target=read_err, daemon=True)]
    for t in th:
        t.start()
    samples, guard = [], False
    while proc.poll() is None:
        try:
            rss = group_rss_mib(proc.pid)
        except (ValueError, ProcessLookupError):
            rss = 0.0
        samples.append((time.monotonic() - t0, rss))
        if rss > GUARD_MIB:
            guard = True
            os.killpg(proc.pid, signal.SIGKILL)
            break
        if time.monotonic() - t0 > 2 * limit + 600:
            os.killpg(proc.pid, signal.SIGKILL)
            break
        time.sleep(0.5)
    proc.wait()
    for t in th:
        t.join(timeout=30)
    stderr = "".join(err)
    (RAW / f"{stem}.{name}.out").write_text("".join(out_lines) + "\n--- stderr ---\n" + stderr)
    with open(RAW / f"{stem}.{name}.timeline.csv", "w", newline="") as fh:
        w = csv.writer(fh)
        w.writerow(["seconds", "kind", "value"])
        for s, v in samples:
            w.writerow([f"{s:.1f}", "rss_mib", f"{v:.0f}"])
        for s, ln in stamped:
            w.writerow([f"{s:.1f}", "line", ln])
    m = re.search(r"(\d+)\s+maximum resident set size", stderr)
    user = re.search(r"([\d.]+)\s+user", stderr)
    real = re.search(r"([\d.]+)\s+real", stderr)
    row = dict(config=name, binary_sha=D.sha(binary), limit=limit, exit_code=proc.returncode, guard=int(guard),
               peak_mib=round(int(m.group(1)) / 2**20) if m else "", sampled_peak_mib=round(max((v for _, v in samples),
                                                                                                 default=0)),
               user=user.group(1) if user else "", real=real.group(1) if real else "")
    text = "".join(out_lines)
    row["status"] = ("optimum" if re.search(r"^s OPTIMUM", text, re.M) else
                     "guard" if guard else "timeout" if "INTERRUPTED" in text else f"exit {proc.returncode}")
    mem = [(s, ln) for s, ln in stamped if ln.startswith("c acdc-mem ")]
    for s, ln in mem:
        k = "enc_start" if "encoder start" in ln else "enc_end"
        rss = re.search(r"rss (-?\d+) MiB", ln)
        row[f"{k}_s"] = f"{s:.1f}"
        row[f"{k}_rss"] = rss.group(1) if rss else ""
        if k == "enc_end":
            pk = re.search(r"peak rss (-?\d+) MiB", ln)
            row["enc_end_peak"] = pk.group(1) if pk else ""
    os_ = [s for s, ln in stamped if ln.startswith("o ")]
    row.update(first_o_s=f"{os_[0]:.1f}" if os_ else "", o_lines=len(os_))
    return row


def do_run(a):
    RAW.mkdir(parents=True, exist_ok=True)
    lists = [r for r in csv.DictReader(open(RES / "c49_lists.csv")) if r["hash"].startswith(a.hash)]
    if len(lists) != 1:
        sys.exit(f"{len(lists)} instances with a hash starting {a.hash}")
    inst = lists[0]
    src = D.REPO / inst["file"]
    TMP.mkdir(parents=True, exist_ok=True)
    path = TMP / f"{inst['hash']}.wcnf"
    if src.suffix == ".xz":
        with open(path, "wb") as fh:
            subprocess.run(["xz", "-dc", str(src)], stdout=fh, check=True)
    else:
        path = src
    rows = list(csv.DictReader(open(OUT))) if OUT.exists() else []
    try:
        for name in a.configs.split(","):
            if a.max_load:
                import c19_progress as P  # noqa: E402
                P.wait_for_load(a.max_load)
            print(f"{name} on {inst['family']} {inst['hash'][:8]} ({time.strftime('%H:%M:%S')})", flush=True)
            # 24 Nov: the binary's checksum in the file names, so that a later build does not overwrite a run's files
            row = run_one(name, path, a.limit, f"{inst['hash'][:12]}.{D.sha(CONFIGS[name][0])}")
            row.update(hash=inst["hash"], family=inst["family"], kind=inst["kind"],
                       text_mib=round(path.stat().st_size / 2**20))
            rows.append(row)
            with open(OUT, "w", newline="") as fh:
                w = csv.DictWriter(fh, fieldnames=FIELDS, extrasaction="ignore")
                w.writeheader()
                w.writerows(rows)
            print(f"  {row['status']}, peak {row['peak_mib']} MiB, encoder start {row.get('enc_start_s', '-')} s at "
                  f"{row.get('enc_start_rss', '-')} MiB, end {row.get('enc_end_s', '-')} s at {row.get('enc_end_rss', '-')} "
                  f"MiB ({time.strftime('%H:%M:%S')})", flush=True)
    finally:
        if path.parent == TMP and path.exists():
            path.unlink()
    return do_report(a)


def do_report(a):
    rows = list(csv.DictReader(open(OUT)))
    for r in rows:
        print(f"{r['family']} {r['hash'][:8]} {r['config']:8s} {r['status']:8s} peak {r['peak_mib']:>6} MiB; encoder "
              f"{r['enc_start_s'] or '-'} s ({r['enc_start_rss'] or '-'} MiB) to {r['enc_end_s'] or '-'} s "
              f"({r['enc_end_rss'] or '-'} MiB); first o at {r['first_o_s'] or '-'} s")
        tl = RAW / f"{r['hash'][:12]}.{r['binary_sha']}.{r['config']}.timeline.csv"
        if tl.exists():
            pts = [(float(x["seconds"]), float(x["value"])) for x in csv.DictReader(open(tl)) if x["kind"] == "rss_mib"]
            marks = []
            for t in range(0, int(pts[-1][0]) + 10, 10):
                near = [v for s, v in pts if t - 0.5 <= s <= t + 0.5]
                if near:
                    marks.append(f"{t}s {near[0]:.0f}")
            print("   rss MiB every 10 s: " + ", ".join(marks))
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("--hash", required=True)
    r.add_argument("--limit", type=int, default=120)
    r.add_argument("--configs", default="maxcdcl,maxacdc")
    r.add_argument("--max-load", type=float, default=4.0)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
