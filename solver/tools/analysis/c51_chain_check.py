#!/usr/bin/env python3
"""C51 (24 Nov): the escape chains written in their inlined form, checked on real files against the previous version.

    python3 -I tools/analysis/c51_chain_check.py run [--jobs 6] [--max-mib 10]
    python3 -I tools/analysis/c51_chain_check.py report

The user, 24 Nov: "Yes please" (notes/c51_encoder_memory.md, approaches 1 and 2). encWriteEscapes now writes a chain
as encInline's first round leaves it, making only the links that round keeps, and encEscLit holds an entry only for the
clauses with escapes. The final encoding must be the same set of clauses with the same numbering of the auxiliary
variables; only the order of the clauses may differ. The sample: for each family whose encodings use chains in the yield
version's long test (results/c51_yield_enccheck.csv, esc_clauses_chain > 0), its smallest instance up to --max-mib of
text (one per family and kind; the chains' shapes differ by family). The debug builds before (the switch version,
results/raw/c51_switch_identity/*_debug_*) and after, each with the default switches and -acdc-encode-dump (3 s, then 30 s
if the encoder has not finished), must write:
  - the same clauses (the "c acdc-enc clause" lines, compared as sorted lists);
  - every other dump line the same, in the same order (constraints, removed escapes, the formula);
  - the same summary except the search's counters (c46_check.SEARCH_KEYS).
Rows go to results/c51_chain_check.csv, outputs to results/raw/c51_chain_check/.
"""
import argparse
import csv
import json
import subprocess
import sys
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
from solver_input import original_input_flags  # noqa: E402
import c35_enccheck as E  # noqa: E402
import c46_check as C46  # noqa: E402
import c49_enccheck as B  # noqa: E402

RES = D.RES
RAW = RES / "raw" / "c51_chain_check"
OUT = RES / "c51_chain_check.csv"
TMP = B.TMP.parent / "c51_chain_tmp"
OLD = {"maxacdc": RES / "raw" / "c51_switch_identity" / "maxacdc_debug_933e84980cf0",
       "wmaxacdc": RES / "raw" / "c51_switch_identity" / "wmaxacdc_debug_0eaf65217a6b"}
NEW = {s: C46.SIMP[s] / s for s in OLD}
LIMITS = [3, 30]
FIELDS = ["family", "kind", "hash", "solver", "text_bytes", "chains", "clauses", "aux", "result", "detail"]


def summary(text):
    js = None
    for ln in text.splitlines():
        if ln.startswith("c acdc-encode {"):
            js = json.loads(ln[len("c acdc-encode "):])
    return js


def complete(text):
    js = summary(text)
    written = sum(1 for ln in text.splitlines() if ln.startswith("c acdc-enc clause "))
    return js is not None and js.get("rounds", 0) >= 1 and written == js.get("clauses", -1)


def split(text):
    clauses, other = [], []
    for ln in text.splitlines():
        if ln.startswith("c acdc-enc clause "):
            clauses.append(ln)
        elif ln.startswith("c acdc-enc "):
            other.append(ln)
    js = summary(text) or {}
    for k in C46.SEARCH_KEYS:
        js.pop(k, None)
    return sorted(clauses), other, js


def run_enc(binary, path, outfile):
    text = ""
    for limit in LIMITS:
        cmd = [str(binary), *original_input_flags(binary), *E.DEFAULT,
               "-acdc-encode-dump", "-rnd-seed=1", f"-cpu-lim={limit}", path]
        text = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=4 * limit + 120).stdout
        if complete(text):
            break
    outfile.write_text(text)
    return text


def instances(max_mib):
    best = {}
    for r in csv.DictReader(open(RES / "c51_yield_enccheck.csv")):
        if not r["enc"] or json.loads(r["enc"]).get("esc_clauses_chain", 0) == 0:
            continue
        if int(r["text_bytes"]) > max_mib * 2**20:
            continue
        k = (r["family"], r["kind"])
        if k not in best or int(r["text_bytes"]) < int(best[k]["text_bytes"]):
            best[k] = r
    return sorted(best.values(), key=lambda r: int(r["text_bytes"]))


def task(r):
    kind, h, solver = r["kind"], r["hash"], r["solver"]
    outdir = RAW / kind
    outdir.mkdir(parents=True, exist_ok=True)
    row = {k: r[k] for k in ("family", "kind", "hash", "solver", "text_bytes")}
    row["chains"] = json.loads(r["enc"]).get("esc_clauses_chain", "")
    TMP.mkdir(parents=True, exist_ok=True)
    tmp = TMP / f"{kind}_{h}.wcnf"
    try:
        with open(tmp, "wb") as fh:
            subprocess.run(["xz", "-dc", str(D.REPO / r["file"])], stdout=fh, check=True)
        old = run_enc(OLD[solver], str(tmp), outdir / f"{h}.old.txt")
        new = run_enc(NEW[solver], str(tmp), outdir / f"{h}.new.txt")
        js = summary(new) or {}
        row.update(clauses=js.get("clauses", ""), aux=js.get("aux", ""))
        if not complete(old) or not complete(new):
            row.update(result="incomplete", detail="")
        else:
            (ca, oa, sa), (cb, ob, sb) = split(old), split(new)
            if ca != cb:
                extra = sorted(set(cb) - set(ca))[:1]
                missing = sorted(set(ca) - set(cb))[:1]
                row.update(result="different clauses", detail=f"{len(ca)} / {len(cb)}; missing {missing}; extra {extra}")
            elif oa != ob:
                i = next((i for i, (p, q) in enumerate(zip(oa, ob)) if p != q), min(len(oa), len(ob)))
                row.update(result="different lines",
                           detail=f"line {i}: {(oa[i] if i < len(oa) else '-')[:120]} / {(ob[i] if i < len(ob) else '-')[:120]}")
            elif sa != sb:
                diff = {k: (sa.get(k), sb.get(k)) for k in set(sa) | set(sb) if sa.get(k) != sb.get(k)}
                row.update(result="different summary", detail=json.dumps(diff)[:300])
            else:
                row.update(result="same", detail="")
    except Exception as e:  # recorded, so that one failing run does not stop the batch
        row.update(result=f"error {type(e).__name__}: {e}"[:200])
    finally:
        if tmp.exists():
            tmp.unlink()
    return row


def do_run(a):
    RAW.mkdir(parents=True, exist_ok=True)
    D.check_label(RAW, dict(old={s: D.sha(p) for s, p in OLD.items()}, new={s: D.sha(p) for s, p in NEW.items()},
                            flags=E.DEFAULT, limits=LIMITS, max_mib=a.max_mib))
    jobs = instances(a.max_mib)
    print(f"{len(jobs)} instances, one per family and kind", flush=True)
    rows = []
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for fut in as_completed([ex.submit(task, j) for j in jobs]):
            row = fut.result()
            rows.append(row)
            if row["result"] != "same":
                print(f"  {row['family'][:30]:30s} {row['result']} {row.get('detail', '')[:200]}", flush=True)
    rows.sort(key=lambda r: int(r["text_bytes"]))
    with open(OUT, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=FIELDS, extrasaction="ignore")
        w.writeheader()
        w.writerows(rows)
    return do_report(a)


def do_report(a):
    rows = list(csv.DictReader(open(OUT)))
    by = defaultdict(int)
    for r in rows:
        by[r["result"]] += 1
    print(f"{len(rows)} instances: {dict(by)}; chains in all {sum(int(r['chains'] or 0) for r in rows)}")
    for r in rows:
        if r["result"] != "same":
            print(f"  {r['family']} {r['kind']} {r['hash'][:8]}: {r['result']} {r['detail'][:250]}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("--jobs", type=int, default=6)
    r.add_argument("--max-mib", type=float, default=10)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
