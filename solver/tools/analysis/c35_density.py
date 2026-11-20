#!/usr/bin/env python3
"""C35 (20 Nov): how dense the original formula's solutions are, from the models MaxCDCL prints, against the gains.

    python3 -I tools/analysis/c35_density.py

The user, 20 Nov: "So, solution density is the best predictor if constraints will work. Many forced variables means a
smaller solution set. An early sampling estimator can thus be used"; then: "Density of the solution space of the
original formula before any constraints are added." No runs: the model (the v line) of MaxCDCL's stored runs, seed 1,
on C35's screen (results/raw/c35_screen/) and hour runs (results/raw/c35_hour/), and on the progress set
(results/raw/c19_progress_maxcdcl/, the lowest seed stored). Runs that do not solve print no model and are left out.

For a model x of cost c: a variable is free when flipping it keeps every hard clause and leaves the cost at c, and
forced otherwise. Free variables of which no two share a clause can be flipped in any combination without changing the
cost. So the formula has at least 2^k assignments of cost c, where k is the size of such a set (here a greedy one), and
the density of those assignments among all 2^n is at least 2^(k - n).

Beside it, the gain: on the screen MaxACDC's default against MaxCDCL (conflicts and CPU time where both solve, else the
best costs); on the progress set C20's (MaxACDC's instructions divided by MaxCDCL's for C20's settings, 10 seeds).
"""
import csv
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c19_dev as D  # noqa: E402
import c19_progress as P  # noqa: E402
import c35_screen as SCR  # noqa: E402

RES = D.RES
C20_GAIN = {"gen-maxcut-reg4-160_s1.mc": "0.69", "gen-random_support-80_s3": "0.84", "gen-maxcut-sbm-140_s1.mc": "0.88",
            "gen-gnp-d16-90_s2": "1.00", "pm1s_100.9": "1.01", "max_cut_60_420_6.asc": "1.01", "pm1s_100.1": "about 1",
            "max_cut_60_500_6.asc": "1.12"}


def model(out):
    v = "".join(line[1:].strip() for line in open(out) if line.startswith("v"))
    return v if v and set(v) <= {"0", "1"} else None


def clauses(path):
    """(n, [(weight or None for hard, [literals])])."""
    top, out, n = None, [], 0
    for line in open(D.REPO / D.wcnf_of(path)):
        t = line.split()
        if not t or line[0] == "c":
            continue
        if t[0] == "p":
            top = int(t[4]) if len(t) > 4 else None
            n = int(t[2])
            continue
        lits = [int(x) for x in t[1:-1]]
        hard = t[0] == "h" or (top is not None and int(t[0]) >= top)
        out.append((None if hard else int(t[0]), lits))
        n = max(n, max((abs(x) for x in lits), default=0))
    return n, out


def density(path, x):
    """(n, free, forced, k): free and forced variables of model x, and a greedy set of k free variables of which no two
    share a clause."""
    n, cls = clauses(path)
    val = [False] + [x[i] == "1" for i in range(n)]
    delta = [0] * (n + 1)  # the change of the cost when the variable flips
    blocked = [False] * (n + 1)  # the flip breaks a hard clause
    nbr = [set() for _ in range(n + 1)]
    for w, lits in cls:
        true = [l for l in lits if val[abs(l)] == (l > 0)]
        vs = {abs(l) for l in lits}
        for a in vs:
            nbr[a] |= vs - {a}
        if len(true) == 1:
            v = abs(true[0])
            if w is None:
                blocked[v] = True
            else:
                delta[v] += w
        elif not true and w is not None:
            for v in vs:
                delta[v] -= w
    free = [v for v in range(1, n + 1) if not blocked[v] and delta[v] == 0]
    improving = sum(1 for v in range(1, n + 1) if not blocked[v] and delta[v] < 0)
    fs, pick = set(free), []
    for v in sorted(free, key=lambda v: len(nbr[v] & fs)):
        if v in fs:
            pick.append(v)
            fs -= nbr[v] | {v}
    return n, len(free), n - len(free) - improving, improving, len(pick)


def screen_rows():
    runs = {(r["config"], r["instance"]): r for r in csv.DictReader(open(SCR.OUT_CSV))}
    for p in SCR.instances():
        x, y = runs[("maxcdcl", p)], runs[("maxacdc", p)]
        if x["status"] == "ok" and y["status"] == "ok":
            gain = (f"conflicts {int(y['conflicts']) / int(x['conflicts']):.2f}, "
                    f"time {float(y['user']) / max(float(x['user']), 0.01):.2f}")
        else:
            gain = f"not both solved; best {x['best'] or '-'} / {y['best'] or '-'}"
        yield SCR.family(p), p, SCR.RAW / "out" / "maxcdcl" / D.raw_name(p, 1), gain


def progress_rows():
    """The lowest seed with a model (seed 1 of the progress set's MaxCDCL runs is stored elsewhere)."""
    for _, p, _ in P.PROGRESS:
        name = Path(p).name.replace(".wcnf", "")
        if name in C20_GAIN:
            outs = [RES / "raw" / "c19_progress_maxcdcl" / "out" / D.raw_name(p, s) for s in range(1, 11)]
            yield "progress set", p, next((o for o in outs if o.exists() and model(o)), outs[0]), C20_GAIN[name]


def hour_rows():
    """C35's hour runs where MaxCDCL solves (the model is MaxCDCL's)."""
    import c35_hour as H
    runs = H.load()
    for p in H.instances():
        x, y = runs.get(("maxcdcl", p)), runs.get(("maxacdc", p))
        if not x or x["status"] != "ok":
            continue
        if y and y["status"] == "ok":
            gain = (f"conflicts {int(y['conflicts']) / int(x['conflicts']):.2f}, "
                    f"time {float(y['user']) / float(x['user']):.2f} (hour)")
        else:
            gain = "only MaxCDCL solves in the hour" if y else "MaxACDC not run yet"
        yield SCR.family(p) + " (hour)", p, H.RAW / "out" / "maxcdcl" / D.raw_name(p, 1), gain


def symmetric(path):
    """True when complementing every variable maps the soft clauses onto themselves (Max-Cut), so that an assignment
    and its complement cost the same."""
    _, cls = clauses(path)
    a = sorted((w, tuple(sorted(l))) for w, l in cls if w is not None)
    b = sorted((w, tuple(sorted(-x for x in l))) for w, l in cls if w is not None)
    return a == b and not any(w is None for w, _ in cls)


def seeds_table():
    """Table 2: the optimal models of MaxCDCL's seeds on the progress set: how many differ, and how far apart they lie
    (the number of variables with another value; for Max-Cut the smaller of that and its complement's)."""
    print("\nTable 2. The progress set: MaxCDCL's optimal models over its stored seeds")
    print("| instance | gain | variables | optimal models | different ones | distance between two: median, largest | "
          "free variables per model: median |")
    print("|---|---:|---:|---:|---:|---:|---:|")
    for _, p, _ in P.PROGRESS:
        name = Path(p).name.replace(".wcnf", "")
        if name not in C20_GAIN:
            continue
        outs = [RES / "raw" / "c19_progress_maxcdcl" / "out" / D.raw_name(p, s) for s in range(1, 11)]
        ms = [model(o) for o in outs if o.exists() and "s OPTIMUM FOUND" in o.read_text()]
        ms = [m for m in ms if m]
        if len(ms) < 2:
            continue
        sym = symmetric(p)
        n = len(ms[0])

        def dist(a, b):
            d = sum(1 for x, y in zip(a, b) if x != y)
            return min(d, n - d) if sym else d
        canon = set()
        for m in ms:
            comp = "".join("1" if c == "0" else "0" for c in m)
            canon.add(min(m, comp) if sym else m)
        ds = sorted(dist(a, b) for i, a in enumerate(ms) for b in ms[i + 1:])
        frees = sorted(density(p, m)[1] for m in ms)
        print(f"| `{Path(p).name}`{' (Max-Cut)' if sym else ''} | {C20_GAIN[name]} | {n} | {len(ms)} | {len(canon)} | "
              f"{ds[len(ds) // 2]}, {ds[-1]} | {frees[len(frees) // 2]} |")


def main(argv):
    print("Table 1. Free and forced variables in MaxCDCL's model (seed 1; the progress set: its lowest stored seed)")
    print("| group | instance | variables | free | forced | improving | k: free, no two in a clause | k / n | gain |")
    print("|---|---|---:|---:|---:|---:|---:|---:|---|")
    for fam, p, out, gain in list(screen_rows()) + list(hour_rows()) + list(progress_rows()):
        x = model(out) if out.exists() else None
        if x is None:
            continue  # not solved: MaxCDCL prints no model
        n, free, forced, imp, k = density(p, x)
        print(f"| {fam} | `{Path(p).name}` | {n} | {free} | {forced} | {imp} | {k} | {k / n:.2f} | {gain} |")
    seeds_table()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
