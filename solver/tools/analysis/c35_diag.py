#!/usr/bin/env python3
"""C35 (20 Nov): why the constraints do not help on bipartite and pm1s: a diagnostic of three configurations.

    python3 -I tools/analysis/c35_diag.py run
    python3 -I tools/analysis/c35_diag.py report

The user, 20 Nov: "we first need to understand why the constraints are not working for these problems"; then "you can
run the diagnostic". Two instances where MaxACDC gains nothing: the evaluation's maxcut/bipartite maxcut-140-630-0.7-1
and Biq Mac's pm1s_100.1. Three configurations, seed 1, 300 s of CPU each, all six runs at once:
  lemma    Lemma 2.4''s constraints alone at budget 2 (the reference until 19 Nov)
  default  both kinds at budget 2 each (MaxACDC's default since 19 Nov), also with the conflict trail
  every    every constraint of both kinds (no budget)
Each with -acdc-use (the uses of the clauses by kind: K Lemma 2.4''s, N the non-strict ones). Questions: are the
constraints used, does keeping all of them help (the budget keeps fewer than half here), and is the new kind part of the
loss. Rows go to results/c35_diag.csv, the outputs, use files and trails to results/raw/c35_diag/ (not committed).
"""
import argparse
import csv
import shutil
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402

RES = D.RES
LABEL = "c35_diag"
OUT_CSV = RES / f"{LABEL}.csv"
RAW = RES / "raw" / LABEL
BINARY_SHA = "40a3860d429f"
LIMIT, SEED = 300, 1
INSTANCES = ("data/mse/maxcut/maxsat_instances/master_set/unweighted/maxcut/bipartite/maxcut-140-630-0.7-1.wcnf",
             "data/converted/data/biqmac/all/mac/rudy/pm1s_100.1.wcnf")
B2 = ["-acdc-encode", "-acdc-max-delay=5", "-acdc-budget=2", "-acdc-order-delay", "-acdc-order-degree=-1",
      "-acdc-gate-hard-only"]
CONFIGS = {"lemma": B2, "default": B2 + ["-acdc-nonstrict", "-acdc-nonstrict-budget=2"],
           "every": ["-acdc-encode", "-acdc-nonstrict"]}


def name(p):
    return Path(p).name.replace(".wcnf", "")


def do_run(a):
    (RAW / "out").mkdir(parents=True, exist_ok=True)
    frozen = RAW / "maxacdc"
    bsha = D.sha(a.binary)
    if bsha != BINARY_SHA:
        sys.exit(f"{a.binary} is {bsha}; this label is {BINARY_SHA}")
    if not frozen.exists():
        shutil.copy2(a.binary, frozen)
    D.check_label(RAW, dict(binary=bsha, limit=LIMIT, seed=SEED, configs=CONFIGS, instances=list(INSTANCES)))
    cm = D.commit()

    def task(j):
        cfg, p = j
        extra = [f"-acdc-use={RAW / (name(p) + '.' + cfg + '.use')}"]
        if cfg == "default":
            extra.append(f"-acdc-conflict-trail={RAW / (name(p) + '.default.trail')}")
        sub = RAW / "out" / cfg
        sub.mkdir(parents=True, exist_ok=True)
        row = D.run_one(frozen, p, CONFIGS[cfg] + extra, SEED, LIMIT, sub)
        row.update(group=LABEL, family=name(p).split("_")[0], instance=p, config=cfg, seed=SEED, limit=LIMIT,
                   binary_sha=bsha, commit=cm)
        return row

    js = [(cfg, p) for p in INSTANCES for cfg in CONFIGS]
    with ThreadPoolExecutor(max_workers=6) as ex:
        rows = list(ex.map(task, js))
    D.append(OUT_CSV, rows, D.FIELDS)
    for r in rows:
        print(f"  {r['config']:8s} {name(r['instance']):24s} {r['status']:8s} {float(r['user'] or 0):6.1f} s, best "
              f"{r['best'] or '-'}, conflicts {r['conflicts']}")
    return 0


def uses(path):
    """Clauses and their uses by kind (K, N) in a use file."""
    kinds = ["ms", "lk_forced", "lk_core1", "lk_core2", "lk_cut", "lk_aux", "ms_forced", "ms_aux"]
    kind_of, tot, ncl, cons, used = {}, {}, {}, {}, {}
    for line in open(path):
        t = line.split()
        if not t:
            continue
        if t[0] in ("K", "N"):
            kind_of[int(t[2])] = t[0]
            cons[t[0]] = cons.get(t[0], 0) + 1
        elif t[0] == "C":
            left = line.split("|")[0].split()
            k = kind_of.get(int(left[2]), "?")
            vals = [int(x) for x in left[8:8 + len(kinds)]]
            ncl[k] = ncl.get(k, 0) + 1
            d = tot.setdefault(k, dict.fromkeys(kinds, 0))
            for n, x in zip(kinds, vals):
                d[n] += x
            if vals[0] or vals[6] or vals[1]:
                used.setdefault(k, set()).add(int(left[2]))
    return cons, ncl, tot, used


def do_report(a):
    rows = {(r["config"], r["instance"]): r for r in csv.DictReader(open(OUT_CSV))}
    for p in INSTANCES:
        print(f"\n{name(p)}")
        for cfg in CONFIGS:
            r = rows.get((cfg, p))
            if r is None:
                continue
            c = int(r["conflicts"] or 0)
            ipc = float(r["instructions"]) / c if c else float("nan")
            print(f"  {cfg:8s} {r['status']:8s} {float(r['user']):6.1f} s, best {r['best'] or '-':>4s}, conflicts {c:7d}, "
                  f"instructions per conflict {ipc / 1e6:5.2f} million")
            u = RAW / f"{name(p)}.{cfg}.use"
            if u.exists():
                cons, ncl, tot, used = uses(u)
                for k in ("K", "N"):
                    if k in cons:
                        t = tot.get(k, {})
                        print(f"           {k}: {cons[k]} constraints, {ncl.get(k, 0)} clauses, used {len(used.get(k, ()))}; "
                              f"forced in the search {t.get('ms_forced', 0)}, in conflict analysis {t.get('ms', 0)}, "
                              f"forced in the lookahead {t.get('lk_forced', 0)}, in cutting lookaheads {t.get('lk_cut', 0)}")
        tr = RAW / f"{name(p)}.default.trail"
        if tr.exists():
            screen(p, tr)
    return 0


def screen(p, tr):
    """In the default's own search: the share of conflicts whose partial assignment breaks a kept or a dropped
    constraint of each kind (by the encoder's mirror at budget 2; c33_nonstrict, c20_trail)."""
    import c20_trail as T
    import c25_usefulness as U
    import c33_nonstrict as Z
    n, f, nh, C, N, _ = Z.both(p)
    sC, sN = [Z.size(c) for c in C], [Z.size(c) for c in N]
    kC, _ = U.kept(C, sC, 2 * f)
    kN, _ = U.kept(N, sN, 2 * f)
    dC = [C[j] for j in range(len(C)) if j not in set(kC)]
    dN = [N[j] for j in range(len(N)) if j not in set(kN)]
    kinds, ubs, levels, vals = T.read_trail(tr, n)
    _, _, after = T.phases(ubs)
    m = len(ubs)
    parts = {"kept Lemma 2.4'": [C[j] for j in kC], "kept new": [N[j] for j in kN], "dropped Lemma 2.4'": dC,
             "dropped new": dN}
    masks = {k: T.broken(vals, cs) > 0 for k, cs in parts.items()}
    anyd = masks["dropped Lemma 2.4'"] | masks["dropped new"]
    print(f"  the default's trail: {m} conflicts, {int(after.sum())} after the final upper bound; kept {len(kC)} of {len(C)} "
          f"Lemma 2.4' and {len(kN)} of {len(N)} new constraints")
    for k, mk in list(masks.items()) + [("any dropped", anyd)]:
        print(f"    breaks {k:20s}: {mk.mean():.1%} of all conflicts, {mk[after].mean() if after.sum() else float('nan'):.1%} after the final upper bound")


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    p = sub.add_parser("run")
    p.add_argument("--binary", default=str(D.REPO / "solver" / "maxacdc" / "code" / "simp" / "maxacdc"))
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
