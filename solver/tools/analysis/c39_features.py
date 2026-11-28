#!/usr/bin/env python3
"""C39 part 2 (26 Nov): the feature table for the decision model, from the observe runs' records
(notes/c39_drop_design.md, "features first, the model later").

    python3 -I tools/analysis/c39_features.py [--show]

The user, 26 Nov: "Let us rather collect features from such runs on which we can later fit a model". Reads every
observe run's output (results/raw/c39_observe_runs/out/*.observe.txt, and the checks' runs in
results/raw/c39_observe/out/*.observe.new.txt) and writes results/c39_features.csv: one row per instance and check,
with the features of the window from the search's start to the check (the decision the model would make there) and
of the window since the previous check, computed from the running totals (maxacdc/FORK.md, -acdc-drop-observe), and
the instance's stored outcomes per seed (MaxACDC's time over MaxCDCL's; results/c49_trialtest*.csv,
c49_seedcheck.csv). Nothing is fitted here.
"""
import argparse
import csv
import json
import math
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c35_trial as TR  # noqa: E402
import c39_observe_runs as O  # noqa: E402

RES = D.RES
OUT = RES / "c39_features.csv"
SOURCES = [(RES / "raw" / "c39_observe_runs" / "out", "*.observe*.txt"),  # the default seed and seeds 1 and 2
           (RES / "raw" / "c39_observe" / "out", "*.observe.new.txt")]
ENC_KEYS = ["units", "esc_units", "one_clause", "counting", "clauses", "literals", "aux", "esc_aux", "time"]


def startup(text, start):
    """26 Nov (step 1; the user: "Yes, do steps 1 and 2"): what happens before the search, from the run's output:
    what the encoder writes (its summary line), the formula when the search starts (MaxCDCL's lines), the CPU time
    until then and our clauses' share of the formula's clauses."""
    out = {}
    m = re.findall(r"^c acdc-encode (\{.*\})", text, re.M)
    enc = json.loads(m[-1]) if m else {}
    for k in ENC_KEYS:
        out[f"enc_{k}"] = enc.get(k)
    m = re.search(r"Number of variables:\s+(\d+)", text)
    out["vars"] = int(m.group(1)) if m else None
    m = re.search(r"starting search with (\d+) original clauses and (\d+) softLits", text)
    out["start_clauses"], out["start_soft"] = (int(m.group(1)), int(m.group(2))) if m else (None, None)
    m = re.search(r"variable elimination before search: fixedVars (\d+)\(over (\d+)\)", text)
    out["start_fixed"] = int(m.group(1)) if m else None
    out["search_start_cpu"] = start["cum"]["cpu"]
    # our clauses still alive when the search starts, over the formula's clauses then; the start line gives the
    # alive count since 26 Nov ("clauses_alive"); before, only the clauses written, which overcounts when MaxCDCL
    # removes many at the root (haplotype-assembly: 43,930 written, 32,404 clauses in all at the search's start)
    out["our_clause_share"] = (div(start["clauses_alive"], out["start_clauses"])
                               if out["start_clauses"] and "clauses_alive" in start else None)
    return out


def div(x, y):
    return x / y if y else None


def window(a, b):
    """Features of the window between two running-total records a (earlier) and b."""
    d = {k: b[k] - a[k] for k in b if isinstance(b[k], (int, float)) and k in a}
    tt = d["ticks"] + d["lk_ticks"] + d["s_ticks"]
    f = dict(
        cpu=d["cpu"], conflicts=d["conflicts"],
        cost_share=div(d["our_reads"], d["reads"]), conflict_share=div(d["conflicts_ours"], d["conflicts"]),
        prop_share=div(d["forced_ours"], d["forced"]), guard_share=div(d["conflicts_guard"], d["conflicts"]),
        conflicts_per_mtick=div(d["conflicts"], tt / 1e6), conflicts_per_s=div(d["conflicts"], d["cpu"]),
        decisions_per_conflict=div(d["decisions"], d["conflicts"]),
        restarts_per_kconflict=div(1000 * d["restarts"], d["conflicts"]),
        lk_calls_per_conflict=div(d["lk_calls"], d["conflicts"]), lk_success=div(d["lk_success"], d["lk_calls"]),
        lk_props_per_call=div(d["lk_props"], d["lk_calls"]),
        share_ticks_prop=div(d["ticks"], tt), share_ticks_lk=div(d["lk_ticks"], tt), share_ticks_simp=div(d["s_ticks"], tt),
        share_kind_p=div(d["kind_p"], d["conflicts"]), share_kind_s=div(d["kind_s"], d["conflicts"]),
        share_kind_l=div(d["kind_l"], d["conflicts"]),
        mean_level=div(d["sum_level"], d["conflicts"]), mean_lbd=div(d["sum_lbd"], d["analyses"]),
        mean_bt=div(d["sum_bt"], d["analyses"]), solutions=d["solutions"], lbs=d["lbs"])
    return f


def outcomes(st, file):
    out, ratios = {}, []
    for seed in ("d", "1", "2"):
        dd = st.get((file, seed), {})
        b, c = dd.get("base"), dd.get("acdc")
        if not (b and c):
            continue
        sx, sy = b["status"] == "ok", c["status"] == "ok"
        tx, ty = float(b["user"] or 0), float(c["user"] or 0)
        o = TR.judge(sx, tx, sy, ty)
        cap = float(b.get("limit") or 300)  # an unsolved run counts at its limit (a bound): 300 s, census22 600 s
        r = (ty if sy else cap) / max(tx if sx else cap, 0.01)
        out[f"outcome_{seed}"] = o
        out[f"ratio_{seed}"] = round(r, 4)
        if sx or sy:
            ratios.append(r)
    if ratios:
        out["ratio_gmean"] = round(math.exp(sum(math.log(x) for x in ratios) / len(ratios)), 4)
        out["seeds"] = len(ratios)
        labels = {out[k] for k in out if k.startswith("outcome_")}
        out["label"] = labels.pop() if len(labels) == 1 else "mixed"
    return out


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--show", action="store_true")
    a = ap.parse_args(argv[1:])
    st = O.stored()
    files = {}
    for f in ("c49_trialtest.csv", "c49_trialtest2.csv"):
        for r in csv.DictReader(open(RES / f)):
            n = Path(r["name"]).name
            files.setdefault(n.split(".wcnf")[0], (r["family"], r["file"]))  # the observe runs' names
            files.setdefault(n.split(".")[0], (r["family"], r["file"]))      # the checks' names
    if O.OUT.exists():  # the observe runs' own sets (census22: the census instances, named by their hash)
        for r in csv.DictReader(open(O.OUT)):
            files.setdefault(Path(r["name"]).name.split(".wcnf")[0], (r["family"], r["file"]))
    rows = []
    for d, pat in SOURCES:
        paths = sorted(d.glob(pat))
        # a longer run of the same search (c39_observe_runs.py, TAGS: <stem>.observe.h1.txt) replaces the shorter one
        longer = {p.name.split(".observe")[0] for p in paths if p.name.endswith(".observe.h1.txt")}
        for p in paths:
            if p.name.endswith(".observe.txt") and p.name.split(".observe")[0] in longer:
                continue
            stem = p.name.split(".observe")[0]
            ms = re.search(r"\.observe\.s(\d+)(?:\.h1)?\.txt$", p.name)
            seed = ms.group(1) if ms else "d"
            fam, file = files.get(stem, ("?", "?"))
            text = p.read_text(errors="replace")
            m = re.search(r"^c acdc-drop-start (\{.*\})", text, re.M)
            if not m:
                continue  # a record without the features (an earlier build)
            start = json.loads(m.group(1))
            checks = [json.loads(x) for x in re.findall(r"^c acdc-drop (\{.*\})", text, re.M)]
            e = re.search(r"^c acdc-drop-end (\{.*\})", text, re.M)
            end = json.loads(e.group(1)) if e else None
            status = re.findall(r"^s (.*)$", text, re.M)
            oc = outcomes(st, file)
            base = dict(instance=stem, family=fam, file=file, source=p.parent.parent.name, seed=seed,
                        constraints=start["constraints"], clauses=start["clauses"],
                        solved=int(bool(status) and status[-1].strip() == "OPTIMUM FOUND"),
                        outcome=oc.get(f"outcome_{seed}"), ratio=oc.get(f"ratio_{seed}"), **oc,
                        **startup(text, start))
            prev = start["cum"]
            points = [(c["check"], c, c["cum"]) for c in checks]
            if end:
                points.append(("end", end, end["cum"]))
            for k, rec, cum in points:
                row = dict(base, at=k)
                for key, v in window(start["cum"], cum).items():
                    row[f"s_{key}"] = None if v is None else round(v, 5)
                for key, v in window(prev, cum).items():
                    row[f"w_{key}"] = None if v is None else round(v, 5)
                row.update(feasible=cum["feasible"], ub=cum["ub"], rss_mib=cum["rss_mib"], heap_mib=cum["heap_mib"],
                           peak_mib=cum["peak_mib"])
                if k != "end":
                    row.update(rule_all=rec["all"], rule_all_conflicts=rec["all_conflicts"],
                               rule_all_props=rec["all_props"], idle_share=div(rec["unused"], rec["alive"]),
                               present=rec["present"])
                rows.append(row)
                prev = cum
    keys = []
    for r in rows:
        for k in r:
            if k not in keys:
                keys.append(k)
    with open(OUT, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=keys)
        w.writeheader()
        w.writerows(rows)
    print(f"{len(rows)} rows ({len({r['instance'] for r in rows})} instances) in {OUT}")
    if a.show:
        f = lambda v: "-" if v is None or v == "" else (f"{v:.2f}" if isinstance(v, float) else str(v))  # noqa: E731
        print("| instance | label (ratios) | at | cpu | cost | conflicts | literals | lk calls/confl | "
              "conflicts/s | simp ticks | level | lbd |")
        print("|---|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|")
        for r in rows:
            if r["at"] not in (1, "end"):
                continue
            lab = f"{r.get('label', '-')} ({', '.join(f(r.get(k)) for k in ('ratio_d', 'ratio_1', 'ratio_2') if r.get(k))})"
            print(f"| {r['family'][:14]} {r['instance'][:14]} | {lab} | {r['at']} | {f(r['s_cpu'])} | "
                  f"{f(r['s_cost_share'])} | {f(r['s_conflict_share'])} | {f(r['s_prop_share'])} | "
                  f"{f(r['s_lk_calls_per_conflict'])} | {f(r['s_conflicts_per_s'])} | {f(r['s_share_ticks_simp'])} | "
                  f"{f(r['s_mean_level'])} | {f(r['s_mean_lbd'])} |")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
