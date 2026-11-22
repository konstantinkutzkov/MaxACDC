#!/usr/bin/env python3
"""C35 (21 Nov): the encoder check of the census's candidates: which families get constraints that write clauses.

    python3 -I tools/analysis/c35_enccheck.py run [--jobs 6] [--max-load 4] [--retry]
    python3 -I tools/analysis/c35_enccheck.py report
    python3 -I tools/analysis/c35_enccheck.py reparse   # parse the stored outputs again

The user, 21 Nov: "Yes, download them and run the encoder check", on the counting-form families of the census with
few soft literals per variable (notes/results.md, the discovery screen's check): set-covering, drmx-atmostk (weighted),
drmx-cryptogen (weighted), qcp and mpe, fetched on 21 Nov (data/fetch.sh), and kbtree (unweighted, on disk since
13 Nov). Every file of each family once, with MaxACDC's default switches: MaxACDC's default binary (40a3860d429f) on
the unweighted families, WMaxACDC (C41, step 3: 9a79b40c012e) on the weighted ones; seed 1, 3 s of CPU. The encoder
runs once, before the search; a run in which it did not run (rounds 0) is repeated with 30 s. Only the line
`c acdc-encode {...}` is read, and from the log the formula's variables, hard clauses and soft clauses. Rows go to
results/c35_enccheck.csv, outputs to results/raw/c35_enccheck/out/<family>/ (not committed); files already in the
csv are not run again.

report, per family: the files; those where the encoder ran; those where it wrote clauses; the constraints written,
by kind (counting, one clause, units), with the forms of the counting ones and, on the weighted families, those cut
to their 12 heaviest terms; the constraints the budget or the delay gate left out; and the clauses written against
the formula's clauses (median over the files where the encoder ran).
"""
import argparse
import csv
import json
import re
import shutil
import statistics as st
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402

RES = D.RES
LABEL = "c35_enccheck"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
LIMIT, RETRY_LIMIT, SEED = 3, 30, 1
DEFAULT = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay", "-acdc-order-degree=-1",
           "-acdc-gate-hard-only", "-acdc-nonstrict", "-acdc-nonstrict-budget=2"]
BINARIES = {  # name -> (source, checksum)
    "maxacdc": (RES / "raw" / "c35_hour" / "maxacdc", "40a3860d429f"),
    "wmaxacdc": (RES / "raw" / "c41_screen" / "wmaxacdc", "9a79b40c012e"),
}
MSE = "data/mse"
FAMILIES = {  # family -> (folder relative to the repository, binary)
    "set-covering": (f"{MSE}/set-covering/maxsat_instances/master_set/unweighted/set-covering", "maxacdc"),
    "kbtree": (f"{MSE}/kbtree/maxsat_instances/master_set/unweighted/kbtree", "maxacdc"),
    "drmx-atmostk_wt": (f"{MSE}/drmx-atmostk_wt/maxsat_instances/master_set/weighted/drmx-atmostk", "wmaxacdc"),
    "drmx-cryptogen_wt": (f"{MSE}/drmx-cryptogen_wt/maxsat_instances/master_set/weighted/drmx-cryptogen", "wmaxacdc"),
    "qcp_wt": (f"{MSE}/qcp/maxsat_instances/master_set/weighted/qcp", "wmaxacdc"),
    "mpe_wt": (f"{MSE}/mpe/maxsat_instances/master_set/weighted/mpe", "wmaxacdc"),
}
ENC_KEYS = ["rounds", "units", "one_clause", "counting", "void_count", "void_alo", "form_plain", "form_seq",
            "form_gte", "cut", "clauses", "aux", "term_aux", "esc_aux", "budget_kept", "budget_dropped",
            "gate_dropped", "ns_built", "ns_void", "ns_units", "ns_kept", "ns_dropped", "ns_gate_dropped", "time"]
FIELDS = ["family", "instance", "file", "binary", "binary_sha", "limit", "status", "exit_code", "wall", "vars", "hard",
          "soft", "bmo"] + ENC_KEYS + ["enc"]


def files(family):
    """The family's files, one per instance: the .wcnf where both it and its .wcnf.gz exist."""
    folder = D.REPO / FAMILIES[family][0]
    plain = {p.name: p for p in folder.rglob("*.wcnf")}
    gz = {p.name[:-len(".gz")]: p for p in folder.rglob("*.wcnf.gz")}
    out = [str((plain.get(n) or gz[n]).relative_to(D.REPO)) for n in sorted(set(plain) | set(gz))]
    if not out:
        sys.exit(f"no files in {folder}")
    return out


def name_of(f):
    n = Path(f).name
    return n[:-len(".gz")] if n.endswith(".gz") else n


def parse(out):
    row = {}
    m = re.search(r"^c acdc-encode (\{.*\})$", out, re.M)
    enc = json.loads(m.group(1)) if m else {}
    row["enc"] = json.dumps(enc, sort_keys=True) if enc else ""
    for k in ENC_KEYS:
        row[k] = enc.get(k, "")
    for key, pat in (("vars", r"Number of variables:\s+(\d+)"), ("hard", r"Number of clauses:\s+(\d+)"),
                     ("soft", r"nb soft clauses(?: and lits)?: (\d+)")):
        m = re.findall(pat, out)  # the last: on a BMO instance, WMaxCDCL first hardens layers with other solvers
        row[key] = int(m[-1]) if m else ""
    row["bmo"] = "Detected instance is a BMO instance" in out
    row["status"] = ("ok" if re.search(r"^s OPTIMUM FOUND", out, re.M) else
                     "timeout" if "INTERRUPTED" in out else "other")
    return row


def run_one(binary, f, limit, outdir):
    cmd = [str(binary)] + DEFAULT + [f"-rnd-seed={SEED}", f"-cpu-lim={limit}", str(D.REPO / f)]
    t0 = time.monotonic()
    try:
        p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=4 * limit + 60,
                           start_new_session=True)
        out, code = p.stdout.decode(errors="replace"), p.returncode
    except subprocess.TimeoutExpired as e:
        out, code = (e.stdout or b"").decode(errors="replace"), "killed"
    (outdir / f"{name_of(f)}.txt").write_text(out)
    row = parse(out)
    row.update(exit_code=code, wall=round(time.monotonic() - t0, 2), limit=limit)
    return row


def do_reparse(a):
    """Parse the stored outputs again (the formula's sizes from the last solver of the log, 21 Nov)."""
    rows = list(load().values())
    for r in rows:
        out = (RAW / "out" / r["family"] / f"{name_of(r['file'])}.txt").read_text()
        r.update(parse(out))
    OUT_CSV.unlink()
    D.append(OUT_CSV, rows, FIELDS)
    print(f"{len(rows)} rows parsed again")
    return 0


def load():
    return {r["file"]: r for r in csv.DictReader(open(OUT_CSV))} if OUT_CSV.exists() else {}


def do_run(a):
    frozen = {}
    for name, (src, want) in BINARIES.items():
        dst = RAW / name
        dst.parent.mkdir(parents=True, exist_ok=True)
        if not dst.exists():
            shutil.copy2(src, dst)
        if D.sha(dst) != want:
            sys.exit(f"{dst} is {D.sha(dst)}, not {want}")
        frozen[name] = dst
    D.check_label(RAW, dict(binaries={n: b[1] for n, b in BINARIES.items()}, limit=LIMIT, retry=RETRY_LIMIT,
                            seed=SEED, flags=DEFAULT, families={k: list(v) for k, v in FAMILIES.items()}))
    done = load()
    if a.retry:  # the files whose encoder did not run: their rows are replaced
        again = {f for f, r in done.items() if r["rounds"] in ("", "0")}
        OUT_CSV.unlink()
        D.append(OUT_CSV, [r for f, r in done.items() if f not in again], FIELDS)
        done = load()
    todo = [(fam, f) for fam in FAMILIES for f in files(fam) if f not in done]
    print(f"{len(todo)} files, up to {a.jobs} at a time", flush=True)
    P.wait_for_load(a.max_load)
    t0 = time.time()

    def task(job):
        fam, f = job
        binary = FAMILIES[fam][1]
        outdir = RAW / "out" / fam
        outdir.mkdir(parents=True, exist_ok=True)
        row = run_one(frozen[binary], f, LIMIT, outdir)
        if row["rounds"] in ("", 0):  # also on BMO instances, whose layers are hardened first (21 Nov)
            row = run_one(frozen[binary], f, RETRY_LIMIT, outdir)
        row.update(family=fam, instance=name_of(f)[:-len(".wcnf")], file=f, binary=binary,
                   binary_sha=BINARIES[binary][1])
        return row

    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        futs = [ex.submit(task, j) for j in todo]
        for k, fut in enumerate(as_completed(futs), 1):
            row = fut.result()
            D.append(OUT_CSV, [row], FIELDS)
            if k % 25 == 0 or k == len(todo):
                print(f"  {k}/{len(todo)}, {time.time() - t0:.0f} s", flush=True)
    print(f"ended {time.strftime('%Y-%m-%d %H:%M:%S')}", flush=True)
    return 0


def num(x):
    try:
        return float(x)
    except (TypeError, ValueError):
        return 0.0


def do_report(a):
    rows = load()
    print("| family | files | encoder ran | wrote clauses | counting written (files) | forms plain / seq / gte | "
          "cut | one clause | units | left out: budget / gate | clauses / formula (median) |")
    print("|---|---:|---:|---:|---|---|---:|---:|---:|---|---:|")
    for fam in FAMILIES:
        rs = [r for r in rows.values() if r["family"] == fam]
        ran = [r for r in rs if num(r["rounds"]) >= 1]
        wrote = [r for r in ran if num(r["clauses"]) > 0]
        s = lambda k: int(sum(num(r[k]) for r in ran))  # noqa: E731
        cfiles = sum(1 for r in ran if num(r["counting"]) > 0)
        ratio = [num(r["clauses"]) / max(1.0, num(r["hard"]) + num(r["soft"])) for r in ran]
        print(f"| {fam} | {len(rs)} | {len(ran)} | {len(wrote)} | {s('counting'):,} ({cfiles}) | "
              f"{s('form_plain'):,} / {s('form_seq'):,} / {s('form_gte'):,} | {s('cut'):,} | {s('one_clause'):,} | "
              f"{s('units'):,} | {s('budget_dropped') + s('ns_dropped'):,} / {s('gate_dropped') + s('ns_gate_dropped'):,} | "
              f"{st.median(ratio) if ratio else float('nan'):.3f} |")
        bmo = sum(1 for r in rs if r["bmo"] == "True")
        if bmo or len(ran) < len(rs):
            print(f"|   {fam}: BMO {bmo}, encoder not run {len(rs) - len(ran)} | | | | | | | | | | |")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    p = sub.add_parser("run")
    p.add_argument("--jobs", type=int, default=6)
    p.add_argument("--max-load", type=float, default=4.0)
    p.add_argument("--retry", action="store_true", help="run again the files whose encoder did not run")
    sub.add_parser("report")
    sub.add_parser("reparse")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report, "reparse": do_reparse}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
