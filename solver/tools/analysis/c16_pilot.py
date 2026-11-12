#!/usr/bin/env python3
"""C16, step 3: pilots of the switch -acdc-rename-map (solver/PLAN.md, C16). Seconds per run, a few seeds: not the grid.

    python3 tools/analysis/c16_pilot.py regress [--seeds 1,2]   # switch off: the same search as the C13 grid's rows
    python3 tools/analysis/c16_pilot.py loss    [--seeds 1,2]   # switch off: what the old code skips, from the counters
    python3 tools/analysis/c16_pilot.py pilot   [--seeds 1-8]   # switch on against off: exactness, leaks, rebuild cost, effect

The runs are those of tools/analysis/c13_grid.py (the same instances, `-rnd-seed`, /usr/bin/time -l for the
instructions retired), on the three instances of the C11 profile. The counters come from the line
`c acdc-rename {...}` of the fork (see maxacdc/FORK.md): an event is [conflicts, kind, masters, oldGoneOwn,
oldGoneTerm, oldLive, newLive, dropOwn, dropNeg, dropNever, termsOut, renamed].
"""
import argparse
import csv
import json
import math
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import c13_grid as g  # noqa: E402

BINARY = g.DEFAULT_BINARY
TRIO = ["maxcut-reg4_s4", "gnp-d16_s9", "pm1s_80.1"]
OPTIMA = {"maxcut-reg4_s4": 36, "gnp-d16_s9": 68, "pm1s_80.1": 78}


def run(instance, flags, seed, binary=BINARY, timeout=900):
    path = g.REPO_DIR / g.INSTANCES[instance]
    cmd = ["/usr/bin/time", "-l", str(binary), *flags, f"-rnd-seed={seed}", str(path)]
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    row = g.parse_run(p.stdout, p.stderr)
    row["exit_code"] = p.returncode
    for key, tag in (("rename", "c acdc-rename"), ("fixed", "c acdc-fixed")):
        m = re.findall(rf"^{tag} (\{{.*\}})", p.stdout, re.M)
        row[key] = json.loads(m[-1]) if m else None
    return row


def parse_seeds(text):
    out = []
    for part in text.split(","):
        a, _, b = part.partition("-")
        out += list(range(int(a), int(b) + 1)) if b else [int(a)]
    return out


def gm(xs):
    return math.exp(sum(math.log(x) for x in xs) / len(xs))


def regress(seeds):
    rows = {(r["instance"], r["config"], int(r["seed"])): r for r in csv.DictReader(open(g.DEFAULT_CSV))}
    bad = 0
    for inst in TRIO:
        for cfg in ("check", "c13"):
            for s in seeds:
                r = run(inst, g.CONFIGS[cfg], s)
                ref = rows[(inst, cfg, s)]
                same = all(str(r[k]) == ref[k] for k in ("conflicts", "decisions", "propagations", "optimum"))
                bad += not same
                print(f"{inst:16s} {cfg:6s} seed {s}: conflicts {r['conflicts']} (grid {ref['conflicts']}), instructions "
                      f"{r['instructions']} (grid {ref['instructions']}) {'SAME' if same else 'DIFFERENT'}", flush=True)
    print("runs that differ from the grid's rows:", bad)
    return bad


def loss(seeds):
    for cfg in ("check", "c13"):
        for inst in TRIO:
            for s in seeds:
                r = run(inst, g.CONFIGS[cfg], s)
                j, f = r["rename"], r["fixed"]
                calls = f["checks"] + f["checks_pref"] + j["check_gone_own"]  # every call of pcCheck and pcCheckPref
                skipped = j["check_gone_own"] + j["check_gone_term"]
                text = f"{cfg:6s} {inst:16s} seed {s}: conflicts {r['conflicts']}; main search: {skipped} of {calls} check calls skipped ({100 * skipped / calls:.1f}%)"
                if j["lk_cons_sum"]:
                    n = j["lk_cons_sum"]
                    text += (f"; lookahead: of {n} constraint-calls, live {100 * j['lk_live_sum'] / n:.1f}%, satisfied "
                             f"{100 * j['lk_satisfied_sum'] / n:.1f}%, lost {100 * (j['lk_gone_own_sum'] + j['lk_gone_term_sum']) / n:.1f}%")
                print(text, flush=True)
                print("   old code's live constraints after each event [conflicts, kind, live of masters]:",
                      [[e[0], e[1], f"{e[5]}/{e[2]}"] for e in j["events"]], flush=True)


def pilot(seeds, jobs=4):
    work = [(i, cfg, on, s) for i in TRIO for cfg in ("check", "c13") for on in (False, True) for s in seeds]

    def one(a):
        inst, cfg, on, s = a
        r = run(inst, [*g.CONFIGS[cfg], *(["-acdc-rename-map"] if on else [])], s)
        j = r["rename"] or {}
        leaks = (j.get("check_gone_own", 0) + j.get("check_gone_term", 0) + j.get("lk_gone_own_sum", 0)
                 + j.get("lk_gone_term_sum", 0)) if on else None
        return a, dict(conflicts=r["conflicts"], instructions=r["instructions"], optimum=r["optimum"], exit=r["exit_code"],
                       leaks=leaks, rebuild_s=j.get("rebuild_seconds"), rebuilds=j.get("rebuilds"))

    with ThreadPoolExecutor(jobs) as pool:
        res = dict(pool.map(one, work))
    bad = [k for k, v in res.items() if v["exit"] != 30 or v["optimum"] != OPTIMA[k[0]]]
    print(f"{len(res)} runs, {len(bad)} wrong or failed; leaks with the switch on: "
          f"{sum(v['leaks'] or 0 for k, v in res.items() if k[2])}; rebuilds per run {min(v['rebuilds'] for k, v in res.items() if k[2])} to "
          f"{max(v['rebuilds'] for k, v in res.items() if k[2])}, at most {max(v['rebuild_s'] for k, v in res.items() if k[2]) * 1000:.2f} ms in a run")
    for cfg in ("check", "c13"):
        for meas in ("instructions", "conflicts"):
            parts, allr = [], []
            for i in TRIO:
                rs = [res[(i, cfg, True, s)][meas] / res[(i, cfg, False, s)][meas] for s in seeds]
                allr += rs
                parts.append(f"{i} {gm(rs):.2f} ({sum(x < 1 for x in rs)}/{len(rs)} seeds lower)")
            print(f"{cfg:6s} {meas:12s} with the switch against without, geometric mean: " + "; ".join(parts) + f"; all {gm(allr):.2f}")
    return res


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", choices=["regress", "loss", "pilot"])
    ap.add_argument("--seeds", default="1,2")
    a = ap.parse_args()
    seeds = parse_seeds(a.seeds)
    if a.mode == "regress":
        sys.exit(1 if regress(seeds) else 0)
    elif a.mode == "loss":
        loss(seeds)
    else:
        pilot(seeds)
