#!/usr/bin/env python3
"""C33, step 1 (19 Nov): the non-strict constraint on the preferred value, without runs (solver/PLAN.md, C33;
notes/c33_design.md).

    python3 -I tools/analysis/c33_nonstrict.py
    python3 -I tools/analysis/c33_nonstrict.py --instance PATH --trail FILE [FILE ...]

C'(v) = C(not l_v) with the bound one higher: "l_v = 0, or setting v to its non-preferred value does not
satisfy strictly more soft clauses" (escapes as for C). Built with tools/analysis/c17_inventory.build, the
mirror of the solver's encInit. For each instance: the size of every C and every C' against the formula, and
what a budget of 2 keeps of each (by size, then variable, first fit; c25_usefulness.kept, the mirror of the
current settings without hard clauses). On the instances with C20's trails (MaxCDCL's own search): the share
of conflicts whose partial assignment breaks a kept C, some C', and some C' but no kept C; over the whole run
and after the final upper bound."""
import sys
from collections import Counter
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parents[2]  # the repository
sys.path.insert(0, str(TOOLS))
sys.path.insert(0, str(TOOLS.parent))
import c17_inventory as inv  # noqa: E402
import c20_trail as T  # noqa: E402
import c25_usefulness as U  # noqa: E402
from wcnf import read as wcnf_read  # noqa: E402

FIVE = [
    "data/converted/data/generated/c19/gen-maxcut-reg4-190/gen-maxcut-reg4-190_s2.mc.wcnf",
    "data/converted/data/generated/c19/gen-maxcut-reg4-190/gen-maxcut-reg4-190_s3.mc.wcnf",
    "data/converted/data/generated/c19/gen-maxcut-reg4-160/gen-maxcut-reg4-160_s3.mc.wcnf",
    "data/generated/c19/gen-random_support-90/gen-random_support-90_s2.wcnf",
    "data/generated/c19/gen-gnp-d16-120/gen-gnp-d16-120_s1.wcnf",
]
MSE = "data/mse/{0}/maxsat_instances/master_set/unweighted/{0}/"
TRAILED = [
    "data/converted/data/generated/c19/gen-maxcut-reg4-160/gen-maxcut-reg4-160_s1.mc.wcnf",
    "data/converted/data/generated/c19/gen-maxcut-sbm-140/gen-maxcut-sbm-140_s1.mc.wcnf",
    "data/generated/c19/gen-gnp-d16-90/gen-gnp-d16-90_s2.wcnf",
    "data/generated/c19/gen-random_support-80/gen-random_support-80_s3.wcnf",
    MSE.format("maxcut") + "random/max_cut_60_420_6.asc.wcnf",
    MSE.format("maxcut") + "random/max_cut_60_500_6.asc.wcnf",
    "data/converted/data/biqmac/all/mac/rudy/pm1s_100.9.wcnf",
    "data/converted/data/biqmac/all/mac/rudy/pm1s_100.1.wcnf",
]
TRAILS = ROOT / "solver/results/raw/c20_trail"
BUDGET = 2.0


def both(path):
    inst = wcnf_read(str(ROOT / path))
    s = inv.setup(inst.num_vars, [tuple(c) for c in inst.hard], [tuple(c) for _, c in inst.soft])
    soft, soft_occ, hard, prop = s["soft"], s["soft_occ"], s["hard"], s["prop"]
    hard_occ = {}
    for i, h in enumerate(hard):
        for x in h:
            hard_occ.setdefault(x, []).append(i)
    C, N, fixed = [], [], 0
    for cf in s["cons"]["fork"]:
        if not cf.void:
            C.append(cf)
        c2 = inv.build(cf.var, -cf.lit, soft, soft_occ, hard, hard_occ)
        c2.bound += 1  # non-strict
        c2.kind = ("fixed" if not c2.esc else "preference") if c2.bound < 0 else "bound"
        c2.void = ""
        inv.classify_void(c2, prop, hard, hard_occ)
        fixed += c2.kind == "fixed"
        if not c2.void:
            N.append(c2)
    return inst.num_vars, len(hard) + len(soft), len(hard), C, N, fixed


def size(c):
    return None if (c.conj or c.disj or c.esc) else U.form_size(c)


def shape(cons):
    """The most common (number of terms, bound) pairs, terms counted with weight."""
    return Counter((c.nterms(), c.bound) for c in cons).most_common(2)


def screen(trail, n, C, Ck, N):
    """One trail: the share of its conflicts whose partial assignment breaks a kept C, every C, some C', and some
    C' but no kept C; over the whole run and after the final upper bound."""
    kinds, ubs, levels, vals = T.read_trail(trail, n)
    bC = T.broken(vals, Ck) > 0
    bN = T.broken(vals, N) > 0
    bCa = T.broken(vals, C) > 0
    _, _, after = T.phases(ubs)
    m, ma = len(ubs), int(after.sum())

    def sh(mask, sub):
        k = int(sub.sum())
        return f"{(mask & sub).sum() / k:.3f}" if k else "nan"

    allm = after | ~after
    print(f"   trail {trail.name}: {m} conflicts, {ma} after the final UB (UB {ubs.max()} to {ubs[-1]});"
          f" kept C {sh(bC, allm)} / {sh(bC, after)};"
          f" every C {sh(bCa, allm)} / {sh(bCa, after)};"
          f" every C' {sh(bN, allm)} / {sh(bN, after)};"
          f" C' and no kept C {sh(bN & ~bC, allm)} / {sh(bN & ~bC, after)}")


def main():
    if len(sys.argv) > 1:  # --instance PATH --trail FILE [FILE ...]: any trail, MaxACDC's own search included
        import argparse
        ap = argparse.ArgumentParser()
        ap.add_argument("--instance", required=True, help="the instance, relative to the repository")
        ap.add_argument("--trail", nargs="+", required=True)
        a = ap.parse_args()
        n, f, nh, C, N, fixed = both(a.instance)
        sC = [size(c) for c in C]
        kC, _ = U.kept(C, sC, BUDGET * f)
        print(f"{Path(a.instance).name}: {len(C)} C, kept at budget 2 {len(kC)}; {len(N)} C'")
        for t in a.trail:
            screen(Path(t), n, C, [C[j] for j in kC], N)
        return
    print("instance | vars | formula | hard | C: n, all/formula, kept at b2 | C': n, all/formula, kept at b2 | C' fixed | shapes C ; C'")
    for path in FIVE + TRAILED:
        n, f, nh, C, N, fixed = both(path)
        sC, sN = [size(c) for c in C], [size(c) for c in N]
        name = Path(path).name.replace(".wcnf", "")
        if None in sC or None in sN:
            print(f"{name} | {n} | {f} | {nh} | terms that are not literals: sizes not mirrored")
            continue
        kC, uC = U.kept(C, sC, BUDGET * f)
        kN, uN = U.kept(N, sN, BUDGET * f)
        print(f"{name} | {n} | {f} | {nh} | {len(C)}, {sum(sC) / f:.2f}, {len(kC)} ({uC / f:.2f})"
              f" | {len(N)}, {sum(sN) / f:.2f}, {len(kN)} ({uN / f:.2f}) | {fixed} | {shape(C)} ; {shape(N)}")
        if path not in TRAILED:
            continue
        Ck = [C[j] for j in kC]
        for trail in sorted(TRAILS.glob(f"{name}.s*.trail")):
            screen(trail, n, C, Ck, N)


if __name__ == "__main__":
    main()
