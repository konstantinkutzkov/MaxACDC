#!/usr/bin/env python3
"""C39 part 2 (27 Nov): where MaxACDC's time goes against MaxCDCL's, from the stored outputs of the pairs (no runs).

    python3 -I tools/analysis/c39_loss_split.py [--min-ratio 1.3]

The user, 27 Nov: "But how can we lose so badly on certain instances to MaxCDCL? We use a limited budget for the
constraints, right? So, we don't overload the formula with clauses. Is it a different solution path causing this? Just
some informed hypothesis analyzing the existing data, no new runs please". For every pair of results/c39_observe_runs.csv
(MaxCDCL without switches and MaxACDC in the observe mode, the same seed) that both solved, from the two outputs in
results/raw/c39_observe_runs/out/:
  - the time: MaxACDC's CPU time until its search starts (the observe mode's start line) and in its search;
  - the conflicts, split at the last improving solution (MaxCDCL's "UB=k succs" lines): finding the optimum, then
    proving it (the last step, "UB=k fails");
  - the time per conflict in the search (MaxCDCL's start is not printed, so its time per conflict includes its start);
  - the formula when the search starts (MaxCDCL's "starting search with N original clauses and S softLits"), the
    variables fixed then, the equivalent literals MaxCDCL substitutes before the search ("clauses modified by k eqLits"),
    and our clauses still alive (the start line).
Rows in results/c39_loss_split.csv.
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
import c39_observe_runs as O  # noqa: E402

OUT = D.RES / "c39_loss_split.csv"


def num(pat, text, cast=float, last=True):
    m = re.findall(pat, text, re.M)
    if not m:
        return None
    v = m[-1] if last else m[0]
    return cast(v[0] if isinstance(v, tuple) else v)


def parse(path):
    t = path.read_text(errors="replace")
    pre = t.split("starting search with", 1)[0]  # what MaxCDCL does before its search
    r = dict(cpu=num(r"^c CPU time\s*:\s*([\d.]+) s", t), conflicts=num(r"^c conflicts\s*:\s*(\d+)", t, int),
             decisions=num(r"^c decisions\s*:\s*(\d+)", t, int), props=num(r"^c propagations\s*:\s*(\d+)", t, int),
             ticks=num(r"^c ticks\s*:\s*([\d.e+]+)", t), lk_ticks=num(r"^c lk_ticks\s*:\s*([\d.e+]+)", t),
             s_ticks=num(r"^c s_ticks\s*:\s*([\d.e+]+)", t),
             start_clauses=num(r"starting search with (\d+) original clauses", t, int),
             start_soft=num(r"starting search with \d+ original clauses and (\d+) softLits", t, int),
             pre_clauses=num(r"variable elimination before search: fixedVars \d+\(over \d+\), clauses (\d+)", pre, int),
             eq_lits=sum(int(x) for x in re.findall(r"clauses modified by (\d+) eqLits", pre)),
             fixed=num(r"ttlFixedVars (\d+)\(", pre, int))
    # the search's steps: improving solutions ("succs") and the last, failed step that proves the optimum
    steps = re.findall(r"^c UB=(\d+) (succs|fails), c\w*nfls=(\d+)", t, re.M)
    succ = [int(c) for _, k, c in steps if k == "succs"]
    r["find"] = succ[-1] if succ else 0
    r["prove"] = (r["conflicts"] or 0) - r["find"]
    r["lk_props"] = num(r"nbLKup: (\d+)\(", t, int)  # unit propagations inside MaxCDCL's lookahead
    m = re.search(r"^c acdc-drop-start (\{.*\})", t, re.M)
    if m:
        s = json.loads(m.group(1))
        r["search_start"], r["alive"] = s["cum"]["cpu"], s.get("clauses_alive")
        e = re.findall(r"^c acdc-drop-end (\{.*\})", t, re.M)
        if e:  # in the search: our clauses' share of the clause reads and of the forced original literals
            d = {k: json.loads(e[-1])["cum"][k] - s["cum"][k] for k in ("reads", "our_reads", "forced", "forced_ours")}
            r["our_reads_share"] = d["our_reads"] / d["reads"] if d["reads"] else None
            r["our_forced_share"] = d["forced_ours"] / d["forced"] if d["forced"] else None
    m = re.findall(r"^c acdc-encode (\{.*\})", t, re.M)
    if m:
        e = json.loads(m[-1])
        r.update(enc_clauses=e.get("clauses"), enc_units=(e.get("units") or 0) + (e.get("esc_units") or 0),
                 enc_time=e.get("time"), counting=e.get("counting"), one_clause=e.get("one_clause"))
    return r


def pairs():
    by = {}
    for r in O.load():
        by.setdefault((r["set"], r["file"], r.get("seed") or "d"), {})[r["config"]] = r
    for (st, f, sd), d in by.items():
        b, c = d.get("base"), d.get("observe")
        if not (b and c) or b["status"] != "ok" or c["status"] != "ok":
            continue
        stem = Path(b["name"]).name.split(".wcnf")[0]
        tag = ("" if sd == "d" else f".s{sd}") + O.TAGS.get(st, "")
        pb, pc = O.RAW / "out" / f"{stem}.base{tag}.txt", O.RAW / "out" / f"{stem}.observe{tag}.txt"
        if pb.exists() and pc.exists():
            yield st, b["family"], stem, sd, parse(pb), parse(pc)


def div(x, y):
    return x / y if x is not None and y else None


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--min-ratio", type=float, default=1.3)
    a = ap.parse_args(argv[1:])
    rows = []
    for st, fam, stem, sd, b, c in pairs():
        search = (c["cpu"] or 0) - (c.get("search_start") or 0)
        rows.append(dict(
            set=st, family=fam, instance=stem, seed=sd, base_s=b["cpu"], acdc_s=c["cpu"], ratio=div(c["cpu"], b["cpu"]),
            acdc_start_s=c.get("search_start"), acdc_search_s=round(search, 2),
            base_conflicts=b["conflicts"], acdc_conflicts=c["conflicts"],
            conflicts_ratio=div(c["conflicts"], b["conflicts"]),
            base_find=b["find"], acdc_find=c["find"], base_prove=b["prove"], acdc_prove=c["prove"],
            find_ratio=div(c["find"], b["find"]), prove_ratio=div(c["prove"], b["prove"]),
            time_per_conflict_ratio=div(div(search, c["conflicts"]), div(b["cpu"], b["conflicts"])),
            work_per_conflict_ratio=div(div((c["ticks"] or 0) + (c["lk_ticks"] or 0) + (c["s_ticks"] or 0), c["conflicts"]),
                                        div((b["ticks"] or 0) + (b["lk_ticks"] or 0) + (b["s_ticks"] or 0), b["conflicts"])),
            base_s_per_gtick=div(b["cpu"], ((b["ticks"] or 0) + (b["lk_ticks"] or 0) + (b["s_ticks"] or 0)) / 1e9),
            acdc_s_per_gtick=div(search, ((c["ticks"] or 0) + (c["lk_ticks"] or 0) + (c["s_ticks"] or 0)) / 1e9),
            base_props_per_conflict=div(b["props"], b["conflicts"]), acdc_props_per_conflict=div(c["props"], c["conflicts"]),
            base_lk_props_per_conflict=div(b["lk_props"], b["conflicts"]),
            acdc_lk_props_per_conflict=div(c["lk_props"], c["conflicts"]),
            our_reads_share=c.get("our_reads_share"), our_forced_share=c.get("our_forced_share"),
            base_start_clauses=b["start_clauses"], acdc_start_clauses=c["start_clauses"],
            clauses_ratio=div(c["start_clauses"], b["start_clauses"]), our_alive=c.get("alive"),
            base_start_soft=b["start_soft"], acdc_start_soft=c["start_soft"], acdc_fixed=c["fixed"],
            base_fixed=b["fixed"], acdc_eq_lits=c["eq_lits"], base_eq_lits=b["eq_lits"],
            enc_clauses=c.get("enc_clauses"), enc_units=c.get("enc_units"), counting=c.get("counting"),
            one_clause=c.get("one_clause")))
    with open(OUT, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=list(rows[0]))
        w.writeheader()
        w.writerows(rows)
    print(f"{len(rows)} pairs that both solved, in {OUT}")
    f = lambda v, d=2: "-" if v is None else (f"{v:.{d}f}" if isinstance(v, float) else str(v))  # noqa: E731
    print("| family | instance | seed | MaxCDCL s | MaxACDC s (start + search) | ratio | conflicts | find | prove | "
          "time per conflict | clauses at start (ours alive) | soft literals at start | fixed | eq. literals |")
    print("|---|---|---|---:|---|---:|---:|---:|---:|---:|---|---|---:|---:|")
    for r in sorted(rows, key=lambda r: -(r["ratio"] or 0)):
        if (r["ratio"] or 0) < a.min_ratio:
            continue
        print(f"| {r['family'][:22]} | {r['instance'][:10]} | {r['seed']} | {f(r['base_s'], 1)} | "
              f"{f(r['acdc_s'], 1)} ({f(r['acdc_start_s'], 1)} + {f(r['acdc_search_s'], 1)}) | {f(r['ratio'])} | "
              f"{f(r['conflicts_ratio'])} | {f(r['find_ratio'])} | {f(r['prove_ratio'])} | "
              f"{f(r['time_per_conflict_ratio'])} | {r['base_start_clauses']} / {r['acdc_start_clauses']} "
              f"({r['our_alive']}) | {r['base_start_soft']} / {r['acdc_start_soft']} | {r['base_fixed']} / "
              f"{r['acdc_fixed']} | {r['base_eq_lits']} / {r['acdc_eq_lits']} |")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
