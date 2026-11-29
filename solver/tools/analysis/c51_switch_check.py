#!/usr/bin/env python3
"""C51 (24 Nov): the switch to the list's order and the records of refuted escapes, checked on real files.

    python3 -I tools/analysis/c51_switch_check.py run [--count 60] [--jobs 6] [--max-mib 20]
    python3 -I tools/analysis/c51_switch_check.py report

The user, 24 Nov: "Yes, implement both". Two changes in both encoders (core/AcdcEncode.cc): a phase of escape tests
switches from its random trial to the list's order once even the lower 95% bound on its yield is high enough
(esc_switches), and the escapes refuted in a round are kept as records for the later rounds, left out there without a
test (esc_carried). The fuzzers' small formulas reach neither: a phase there has fewer than the 257 tests of the first
check, and no refuted longer escape reaches a later round (no record in 600 runs of c18_encode_test's formulas with nets
of 1 to 1000 ticks). This check takes the instances of C49's lists where the yield version's long test
(results/c51_yield_enccheck.csv) had two rounds or more, escapes left out in its last round, and no phase stopped or cut
by the net, smallest first, each with its solver (MaxACDC unweighted, WMaxACDC weighted):

  1. identity: the debug builds before (the yield version, results/raw/c51_yield_check/*_debug_*) and after, with the
     default switches and -acdc-encode-dump, must write the same lines, the escapes left out (dead, nsdead) included,
     and the same summary but for the tests' counters (COUNTERS) and the search's (c46_check.SEARCH_KEYS): where no
     phase stops and the net is not reached, neither the order nor the records change a result. A run of the build
     after that stops a phase is reported apart ("stopped"): the records take the escapes found before out of the
     later rounds' samples, so their yield can be lower than the yield version measured.
  2. records under the net: the build after with the net at a third of the ticks the yield version spent, so that it
     runs out in an early round; every escape left out must be refuted by unit propagation over the dumped hard clauses
     and level-0 literals (as c18_encode_test's step 3; the preferred literal's negation is the escape's literal of the
     line's variable).

Rows go to results/c51_switch_check.csv, outputs to results/raw/c51_switch_check/.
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
LABEL = "c51_switch_check"
RAW = RES / "raw" / LABEL
OUT = RES / f"{LABEL}.csv"
TMP = B.TMP.parent / "c51_switch_tmp"
OLD = {"maxacdc": RES / "raw" / "c51_yield_check" / "maxacdc_debug_cf9b3ee4bae3",
       "wmaxacdc": RES / "raw" / "c51_yield_check" / "wmaxacdc_debug_78b86a63323c"}
NEW = {s: C46.SIMP[s] / s for s in OLD}
LIMITS = [3, 30]
COUNTERS = ("esc_tests", "esc_ticks", "esc_switches", "esc_carried", "trial")
FIELDS = ["kind", "family", "hash", "solver", "text_bytes", "rounds", "identity", "detail", "switches", "carried",
          "stops_new", "net_ticks", "net_skipped", "net_carried", "net_dead", "net_refuted", "net_result"]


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


def enc_lines(text):
    out, summ = [], None
    for ln in text.splitlines():
        if ln.startswith("c acdc-encode {"):
            j = json.loads(ln[len("c acdc-encode "):])
            for k in C46.SEARCH_KEYS + COUNTERS:
                j.pop(k, None)
            summ = "c acdc-encode " + json.dumps(j, sort_keys=True)
        elif ln.startswith("c acdc-enc "):
            out.append(ln)
    return None if summ is None else out + [summ]


def run_enc(binary, path, extra, outfile):
    text = ""
    for limit in LIMITS:
        cmd = [str(binary), *original_input_flags(binary), *E.DEFAULT, *extra,
               "-acdc-encode-dump", "-rnd-seed=1", f"-cpu-lim={limit}", path]
        text = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=4 * limit + 120).stdout
        if complete(text):
            break
    outfile.write_text(text)
    return text


class Prop:
    """Unit propagation with two watched literals and an undo (c17_inventory.Prop, which has no undo)."""

    def __init__(self, n, clauses):
        self.val = [0] * (n + 1)
        self.clauses = [list(c) for c in clauses if len(c) >= 2]
        self.watches = defaultdict(list)
        for i, c in enumerate(self.clauses):
            self.watches[c[0]].append(i)
            self.watches[c[1]].append(i)
        self.trail, self.qhead = [], 0

    def value(self, lit):
        v = self.val[abs(lit)]
        return v if lit > 0 else -v

    def assign(self, lit):
        """False if lit is already false."""
        x = self.value(lit)
        if x:
            return x == 1
        self.val[abs(lit)] = 1 if lit > 0 else -1
        self.trail.append(lit)
        return True

    def undo(self, k):
        for lit in self.trail[k:]:
            self.val[abs(lit)] = 0
        del self.trail[k:]
        self.qhead = k

    def propagate(self):
        """False on a conflict."""
        val = self.val
        while self.qhead < len(self.trail):
            p = self.trail[self.qhead]
            self.qhead += 1
            false_lit = -p
            ws = self.watches.get(false_lit)
            if not ws:
                continue
            i = j = 0
            while i < len(ws):
                ci = ws[i]
                i += 1
                c = self.clauses[ci]
                if c[0] == false_lit:
                    c[0], c[1] = c[1], c[0]
                first = c[0]
                fv = val[abs(first)] if first > 0 else -val[abs(first)]
                if fv == 1:
                    ws[j] = ci
                    j += 1
                    continue
                moved = False
                for k in range(2, len(c)):
                    lk = c[k]
                    if (val[abs(lk)] if lk > 0 else -val[abs(lk)]) != -1:
                        c[1], c[k] = lk, c[1]
                        self.watches[lk].append(ci)
                        moved = True
                        break
                if moved:
                    continue
                ws[j] = ci
                j += 1
                if fv == -1:
                    while i < len(ws):
                        ws[j] = ws[i]
                        j += 1
                        i += 1
                    del ws[j:]
                    return False
                val[abs(first)] = 1 if first > 0 else -1
                self.trail.append(first)
            del ws[j:]
        return True


def check_dead(text):
    """(escapes left out, refuted, first failure): every dead or nsdead escape of the dump refuted by unit propagation
    over the dumped hard clauses and level-0 literals."""
    n, level0, hard, dead = 0, [], [], []
    for ln in text.splitlines():
        if not ln.startswith("c acdc-enc "):
            continue
        f = ln.split()[2:]
        if f[0] == "vars":
            n = int(f[1])
        elif f[0] == "level0":
            level0 = [int(x) for x in f[1:-1]]
        elif f[0] == "hard":
            hard.append([int(x) for x in f[1:-1]])
        elif f[0] in ("dead", "nsdead"):
            dead.append((int(f[1]), [int(x) for x in f[2:-1]]))
    if not dead:
        return 0, 0, ""
    n = max([n] + [abs(x) for c in hard for x in c])
    prop = Prop(n, hard)
    if not all(prop.assign(x) for x in level0 + [c[0] for c in hard if len(c) == 1]) or not prop.propagate():
        return len(dead), 0, "the dumped hard clauses conflict at the root"
    root = len(prop.trail)
    ok, first = 0, ""
    for v, h in dead:
        own = [x for x in h if abs(x) == v]
        if len(own) != 1:
            first = first or f"variable {v}: the escape {h} has no single literal of the variable"
            continue
        refuted = not all(prop.assign(-r) for r in h if r != own[0]) or not prop.propagate()
        prop.undo(root)
        if refuted:
            ok += 1
        else:
            first = first or f"variable {v}: the escape {h} is left out but not refuted"
    return len(dead), ok, first


def instances(count, max_mib):
    rows = []
    for r in csv.DictReader(open(RES / "c51_yield_enccheck.csv")):
        if not r["enc"]:
            continue
        e = json.loads(r["enc"])
        if (e["rounds"] >= 2 and e["esc_dead"] > 0 and e["esc_stops"] == 0 and e["esc_skipped"] == 0
                and int(r["text_bytes"]) <= max_mib * 2**20):
            rows.append(dict(r, e=e))
    rows.sort(key=lambda r: int(r["text_bytes"]))
    return rows[:count]


def task(r):
    kind, h, solver = r["kind"], r["hash"], r["solver"]
    outdir = RAW / kind
    outdir.mkdir(parents=True, exist_ok=True)
    row = {k: r[k] for k in ("kind", "family", "hash", "solver", "text_bytes")}
    row["rounds"] = r["e"]["rounds"]
    TMP.mkdir(parents=True, exist_ok=True)
    tmp = TMP / f"{kind}_{h}.wcnf"
    try:
        with open(tmp, "wb") as fh:
            subprocess.run(["xz", "-dc", str(D.REPO / r["file"])], stdout=fh, check=True)
        old = run_enc(OLD[solver], str(tmp), [], outdir / f"{h}.old.txt")
        new = run_enc(NEW[solver], str(tmp), [], outdir / f"{h}.new.txt")
        js = summary(new) or {}
        row.update(switches=js.get("esc_switches", ""), carried=js.get("esc_carried", ""),
                   stops_new=js.get("esc_stops", ""))
        a, b = enc_lines(old), enc_lines(new)
        if a is None or b is None or not complete(old) or not complete(new):
            row.update(identity="incomplete", detail="")
        elif js.get("esc_stops", 0) or js.get("esc_skipped", 0):
            row.update(identity="stopped", detail="")
        elif a == b:
            row.update(identity="same", detail="")
        else:
            i = next((i for i, (p, q) in enumerate(zip(a, b)) if p != q), min(len(a), len(b)))
            row.update(identity="different",
                       detail=f"line {i}: {(a[i] if i < len(a) else '-')[:150]} / {(b[i] if i < len(b) else '-')[:150]}")
        net = max(1, int(r["e"]["esc_ticks"]) // 3)
        cut = run_enc(NEW[solver], str(tmp), [f"-acdc-esc-ticks={net}"], outdir / f"{h}.net.txt")
        jn = summary(cut) or {}
        nd, ok, first = check_dead(cut) if complete(cut) else (0, 0, "incomplete")
        row.update(net_ticks=net, net_skipped=jn.get("esc_skipped", ""), net_carried=jn.get("esc_carried", ""),
                   net_dead=nd, net_refuted=ok, net_result=first or "ok")
    except Exception as e:  # recorded, so that one failing run does not stop the batch
        row.update(identity=f"error {type(e).__name__}: {e}"[:200])
    finally:
        if tmp.exists():
            tmp.unlink()
    return row


def do_run(a):
    RAW.mkdir(parents=True, exist_ok=True)
    D.check_label(RAW, dict(old={s: D.sha(p) for s, p in OLD.items()}, new={s: D.sha(p) for s, p in NEW.items()},
                            flags=E.DEFAULT, limits=LIMITS, count=a.count, max_mib=a.max_mib))
    jobs = instances(a.count, a.max_mib)
    rows = []
    with ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for k, fut in enumerate(as_completed([ex.submit(task, j) for j in jobs]), 1):
            row = fut.result()
            rows.append(row)
            if row.get("identity") != "same" or row.get("net_result") != "ok":
                print(f"  {row['family'][:28]:28s} {row.get('identity')} {row.get('detail', '')[:160]} net: "
                      f"{row.get('net_result')}", flush=True)
            if k % 20 == 0:
                print(f"  {k}/{len(jobs)}", flush=True)
    rows.sort(key=lambda r: int(r["text_bytes"]))
    with open(OUT, "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=FIELDS, extrasaction="ignore")
        w.writeheader()
        w.writerows(rows)
    return do_report(a)


def do_report(a):
    rows = list(csv.DictReader(open(OUT)))
    num = lambda r, k: int(r[k]) if r.get(k) not in (None, "") else 0  # noqa: E731
    by = defaultdict(int)
    for r in rows:
        by[r["identity"]] += 1
    print(f"{len(rows)} instances; identity: {dict(by)}")
    print(f"  with a phase switched: {sum(num(r, 'switches') > 0 for r in rows)} (switches {sum(num(r, 'switches') for r in rows)}); "
          f"with escapes carried: {sum(num(r, 'carried') > 0 for r in rows)} (carried {sum(num(r, 'carried') for r in rows)})")
    print(f"  under the net: reached on {sum(num(r, 'net_skipped') > 0 for r in rows)}; escapes carried on "
          f"{sum(num(r, 'net_carried') > 0 for r in rows)} ({sum(num(r, 'net_carried') for r in rows)}); left out "
          f"{sum(num(r, 'net_dead') for r in rows)}, refuted {sum(num(r, 'net_refuted') for r in rows)}; "
          f"failures {sum(r['net_result'] != 'ok' for r in rows)}")
    for r in rows:
        if r["identity"] not in ("same", "stopped") or r["net_result"] != "ok":
            print(f"  {r['family']} {r['hash']}: {r['identity']} {r['detail'][:200]} / net: {r['net_result'][:200]}")
    return 0


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd")
    r = sub.add_parser("run")
    r.add_argument("--count", type=int, default=60)
    r.add_argument("--jobs", type=int, default=6)
    r.add_argument("--max-mib", type=float, default=20)
    sub.add_parser("report")
    a = ap.parse_args(argv[1:])
    return {"run": do_run, "report": do_report}.get(a.cmd, lambda _: ap.print_help() or 1)(a)


if __name__ == "__main__":
    sys.exit(main(sys.argv))
