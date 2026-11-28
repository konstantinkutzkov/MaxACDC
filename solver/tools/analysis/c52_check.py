#!/usr/bin/env python3
"""C52 (27 Nov): the checks of -acdc-encode-after, our constraints after MaxCDCL's simplification
(notes/c52_design.md, option A, checks 1 to 3; check 4 is the gate, tools/gate.sh, with the new fuzz configurations).

    python3 -I tools/analysis/c52_check.py identity [--jobs 6]
    python3 -I tools/analysis/c52_check.py maxcut [--jobs 6]
    python3 -I tools/analysis/c52_check.py census [--jobs 6]
    python3 -I tools/analysis/c52_check.py report

The user, 27 Nov: "yes" (implement option A and run checks 1 to 4). The release build under test is
maxacdc/code/simp/maxacdc_release.
  - identity (check 1): without the new switch the same search as the frozen release build of C49's runs
    (c49_runs.frozen()): `base` (no switches) on 4 instances and `acdc` (the default switches) on 8, each to its end,
    C39's identity set (tools/analysis/c39_observe_check.py); the frozen build's rows are those of
    results/c39_observe_check.csv. Equal: status, conflicts, decisions, propagations, the three tick counters, the
    lookahead calls, the optimum.
  - maxcut (check 3, first part): where every soft clause reads back, the constraints are the current mode's: the
    Max-Cut instances with outcomes (the 12 of C39's first data, the 4 census max-cut ones of census22, the 3 spin
    glasses of the identity set), both modes with the default switches for 1 s of CPU; equal: the counts by kind and
    form, the clauses, literals and auxiliary variables, what the budgets kept and dropped.
  - census (check 3, second part): the soft literals read back, over the unweighted census sample with constraints
    (results/c49_sample_enc.csv, the census and anchor rows), each with the new switch and the default switches for
    the CPU limit of its encoder check (3, 30 or 120 s); the line `c acdc-encode-after {...}` comes right after
    MaxCDCL's simplification. The large ones (at least 1 GiB after 3 s or a text of 40 MiB) at most two at a time.
Rows in results/c52_check.csv; outputs in results/raw/c52_check/ (not committed).
"""
import argparse
import csv
import json
import re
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
import c39_observe_check as C  # noqa: E402
import c49_runs as R  # noqa: E402

RES = D.RES
OUT = RES / "c52_check.csv"
RAW = RES / "raw" / "c52_check"
NEW = D.SOLVER / "maxacdc" / "code" / "simp" / "maxacdc_release"
AFTER = ["-acdc-encode-after"]
FIELDS = ["what", "name", "family", "file", "config", "binary_sha", "limit", "status", "exit_code", "user", "real",
          "rss", "conflicts", "decisions", "propagations", "ticks", "lk_ticks", "s_ticks", "lookaheads", "optimum",
          "after", "enc", "started", "ended"]
ENC_KEYS = ["units", "esc_units", "one_clause", "counting", "form_plain", "form_seq", "form_gte", "clauses", "literals",
            "aux", "esc_aux", "term_aux", "budget_kept", "budget_dropped", "budget_used", "ns_kept", "ns_dropped",
            "ns_used", "gate_dropped", "void_count", "void_alo"]
MAXCUT_EXTRA = ["data/mse/maxcut/maxsat_instances/master_set/unweighted/maxcut/spinGlass/HanLin/spinglass5_9.pm3.wcnf",
                "data/mse/maxcut/maxsat_instances/master_set/unweighted/maxcut/spinGlass/HanLin/spinglass5_1.pm3.wcnf",
                "data/mse/maxcut/maxsat_instances/master_set/unweighted/maxcut/spinGlass/toolBarTeam/t5pm3-7777.spn.wcnf"]


def load():
    return list(csv.DictReader(open(OUT))) if OUT.exists() else []


def last_json(pat, text):
    m = re.findall(pat, text, re.M)
    return json.loads(m[-1]) if m else None


def run_job(binary, file, flags, limit, outfile, what, name, family, cfg):
    started = time.strftime("%Y-%m-%d %H:%M:%S")
    path, tmp = R.materialize(file, f"c52_{what}_{name}_{cfg}")
    try:
        row = R.run_one(binary, path, flags, limit, outfile)
    finally:
        if tmp:
            path.unlink(missing_ok=True)
    text = outfile.read_text(errors="replace")
    after = last_json(r"^c acdc-encode-after (\{.*\})", text)
    enc = re.findall(r"^c acdc-encode (\{.*\})", text, re.M)
    row.update(what=what, name=name, family=family, file=file, config=cfg, binary_sha=D.sha(binary), limit=limit,
               after=json.dumps(after) if after else "", enc=enc[-1] if enc else "", started=started,
               ended=time.strftime("%Y-%m-%d %H:%M:%S"))
    return row


def execute(jobs, n, big_key=lambda j: False, max_load=4.0):
    lock = threading.Lock()
    big = threading.BoundedSemaphore(2)
    done = {(r["what"], r["file"], r["config"]) for r in load()}
    todo = [j for j in jobs if (j["what"], j["file"], j["cfg"]) not in done]
    bigs, rest = [j for j in todo if big_key(j)], [j for j in todo if not big_key(j)]
    order = []
    while bigs or rest:
        order += bigs[:2] + rest[:max(n - 2, 1)]
        bigs, rest = bigs[2:], rest[max(n - 2, 1):]
    RAW.mkdir(parents=True, exist_ok=True)
    print(f"{len(order)} runs, {NEW.name} {D.sha(NEW)}, {n} at a time ({time.strftime('%H:%M:%S')})", flush=True)

    def one(j):
        row = run_job(j["binary"], j["file"], j["flags"], j["limit"], RAW / f"{j['what']}.{j['name']}.{j['cfg']}.txt",
                      j["what"], j["name"], j["family"], j["cfg"])
        with lock:
            D.append(OUT, [row], FIELDS)
        print(f"  {j['what']:8s} {j['family'][:20]:20s} {j['name'][:16]:16s} {j['cfg']:7s} {row.get('status', ''):8s} "
              f"user {row.get('user')} ({time.strftime('%H:%M:%S')})", flush=True)

    def job(j):
        if big_key(j):
            with big:
                return one(j)
        return one(j)

    P.wait_for_load(max_load)  # the identity runs compare counts, not times; the load only spaces the runs
    with ThreadPoolExecutor(max_workers=n) as ex:
        list(ex.map(job, order))


def do_identity(a):
    jobs = []
    for what, f in C.instances():
        name = Path(f).name.split(".")[0]
        cfgs = (["base"] if name in C.BASE4 else []) + ["acdc"]
        for cfg in cfgs:
            jobs.append(dict(what=a.what, file=f, name=name, family=what, cfg=cfg, binary=NEW, limit=C.LIMIT,
                             flags=[] if cfg == "base" else list(E.DEFAULT)))
    execute(jobs, a.jobs, big_key=lambda j: j["name"] == "a2bc02ec50e92e85b7218f2afe7fd2b7", max_load=a.max_load)
    return do_report(a)


def maxcut_files():
    out = []
    for r in csv.DictReader(open(RES / "c39_observe_runs.csv")):
        if r["group"] == "maxcut" and r["set"] == "first18" or (r["set"] == "census22" and r["family"] == "max-cut"):
            if r["file"] not in [f for f, _ in out]:
                out.append((r["file"], r["family"]))
    for f in MAXCUT_EXTRA:
        out.append((f, "spin glass"))
    return out


def do_maxcut(a):
    jobs = []
    for f, fam in maxcut_files():
        name = Path(f).name.split(".wcnf")[0]
        for cfg, flags in (("current", list(E.DEFAULT)), ("after", list(E.DEFAULT) + AFTER)):
            jobs.append(dict(what="maxcut", file=f, name=name, family=fam, cfg=cfg, binary=NEW, limit=1, flags=flags))
    execute(jobs, a.jobs, max_load=a.max_load)
    return do_report(a)


def do_census(a):
    jobs = []
    for r in csv.DictReader(open(RES / "c49_sample_enc.csv")):
        if r["kind"] != "unweighted" or r["group"] not in ("census", "anchor"):
            continue
        jobs.append(dict(what="census", file=r["file"], name=r["hash"], family=r["family"], cfg="after", binary=NEW,
                         limit=int(r["limit"] or 3), flags=list(E.DEFAULT) + AFTER,
                         big=int(r["rss"] or 0) >= 2**30 or int(r["text_bytes"] or 0) >= 40 * 2**20))
    execute(jobs, a.jobs, big_key=lambda j: j["big"], max_load=a.max_load)
    return do_report(a)


def do_report(a):
    rows = load()
    ok = True
    # check 1
    frozen = {(r["file"], r["config"]): r for r in csv.DictReader(open(RES / "c39_observe_check.csv"))
              if r["binary"] == "frozen"}
    for tag in sorted({r["what"] for r in rows if r["what"].startswith("identity")}):
        ident = [r for r in rows if r["what"] == tag]
        print(f"check 1 ({tag}): without the new switches the same search as the frozen build")
        for r in ident:
            x = frozen.get((r["file"], r["config"]))
            same = bool(x) and all(str(x.get(k)) == str(r.get(k)) for k in C.SAME)
            ok &= same and r["status"] == "ok"
            print(f"  {r['config']:5s} {r['name'][:30]:30s} {'same' if same else 'DIFFERENT'}: conflicts "
                  f"{x.get('conflicts') if x else '-'} / {r['conflicts']}, optimum {x.get('optimum') if x else '-'} / "
                  f"{r['optimum']}")
    # check 3, Max-Cut
    mc = defaultdict(dict)
    for r in rows:
        if r["what"] == "maxcut":
            mc[r["file"]][r["config"]] = r
    if mc:
        print("check 3a: where every soft clause reads back, the current mode's constraints")
        for f, d in mc.items():
            c, af = d.get("current"), d.get("after")
            if not (c and af and c["enc"] and af["enc"]):
                print(f"  {Path(f).name[:30]:30s} incomplete")
                ok = False
                continue
            ec, ea = json.loads(c["enc"]), json.loads(af["enc"])
            rb = json.loads(af["after"]) if af["after"] else {}
            diff = [k for k in ENC_KEYS if ec.get(k) != ea.get(k)]
            # every soft clause read back (unit soft clauses are units in both modes): no definition that MaxCDCL's
            # own simplification changed; only then must the constraints be the current mode's
            full = bool(rb) and rb.get("read_changed") == 0
            if full:
                ok &= not diff
            print(f"  {Path(f).name[:30]:30s} read back {rb.get('read_back')} of {rb.get('soft')} "
                  f"(units {rb.get('read_unit')}, definitions changed by MaxCDCL {rb.get('read_changed')}); "
                  f"{'the same constraints' if not diff else ('DIFFERENT: ' if full else 'expected to differ: ') + ', '.join(f'{k} {ec.get(k)}/{ea.get(k)}' for k in diff)}")
    # check 3, census
    cen = [r for r in rows if r["what"] == "census"]
    if cen:
        fam = defaultdict(Counter)
        noline = 0
        for r in cen:
            rb = json.loads(r["after"]) if r["after"] else None
            if not rb:
                noline += 1
                fam[r["family"]]["no line"] += 1
                continue
            fam[r["family"]]["instances"] += 1
            for k in ("soft", "read_back", "read_unit", "read_changed"):
                fam[r["family"]][k] += rb[k]
        tot = Counter()
        for c in fam.values():
            tot.update(c)
        print(f"check 3b: the soft literals read back over the census sample: {len(cen)} instances, {noline} without "
              f"the line (MaxCDCL's simplification not over within the limit, or solved before it)")
        print(f"  in all: {tot['soft']} soft literals, read back {tot['read_back']}, unit soft clauses "
              f"{tot['read_unit']}, changed definitions {tot['read_changed']}")
        print("  | family | instances | soft literals | read back | units | changed |")
        for f, c in sorted(fam.items(), key=lambda x: -x[1]["read_changed"]):
            print(f"  | {f[:34]} | {c['instances']} | {c['soft']} | {c['read_back']} | {c['read_unit']} | "
                  f"{c['read_changed']} |")
    bad = [r for r in rows if r["status"] in ("badmodel", "memory guard") or r["status"].startswith("exit")]
    if bad:
        ok = False
        print("runs that failed:", [(r["what"], r["name"], r["config"], r["status"]) for r in bad])
    print("all checks passed" if ok else "a check FAILED or is incomplete")
    return 0 if ok else 1


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    for c in ("identity", "maxcut", "census"):
        p = sub.add_parser(c)
        p.add_argument("--jobs", type=int, default=6)
        p.add_argument("--max-load", type=float, default=4.0)
        p.add_argument("--what", default="identity")  # C53: the identity check of a later build, under its own tag
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"identity": do_identity, "maxcut": do_maxcut, "census": do_census, "report": do_report}.get(
        a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
