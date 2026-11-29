#!/usr/bin/env python3
"""Compare the frozen mixed stay policy with independent A/C controls on identical solver fixtures.

    python3 solver/tools/analysis/warm_policy_controls.py WARM_DIR CONTROLS_DIR --output-prefix PATH

All times include the full native solver process. Use raw stay wall time when comparing independent
processes. Common-prefix normalization only applies to the paired stay/activate continuation study.
"""
import argparse
import csv
import io
import json
from pathlib import Path
from statistics import fmean
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import warm_pairs
from warm_selector import HOUR, PROVED, read_csv


def csv_text(rows):
    stream = io.StringIO(newline="")
    writer = csv.DictWriter(stream, fieldnames=rows[0], lineterminator="\n")
    writer.writeheader()
    writer.writerows(rows)
    return stream.getvalue()


def audit(warm, controls):
    w, c = [json.loads((p / "config.json").read_text()) for p in (warm, controls)]
    for key in ("binary_sha256", "cases", "seed", "cpu_limit_s", "wall_limit_s"):
        if w[key] != c[key]:
            raise ValueError(f"control setup differs in {key}")
    if any(w["binary_sha256"] != warm_pairs.pilot.sha256(p / "maxacdc_release") for p in (warm, controls)):
        raise ValueError("solver artifact does not match the measured build")
    if c["arms"] != {name: warm_pairs.pilot.ARMS[name] for name in ("A", "C")}:
        raise ValueError("unexpected A/C controls")
    expected = [*c["arms"]["C"], "-no-acdc-low-degree", "-acdc-warm-conflicts=0", "-acdc-warm=1"]
    if [f for f in w["arms"]["stay"] if f != "-acdc-warm-fingerprint"] != expected:
        raise ValueError("stay flags do not match the frozen mixed policy")
    paired = list(csv.DictReader(io.StringIO(warm_pairs.summarize(warm))))
    rows = read_csv(controls / "runs.csv") + [r for r in paired if r["arm"] == "stay"]
    by_key = {(r["hash"], r["arm"]): r for r in rows}
    if len(by_key) != len(rows) or len(rows) != 3 * len(c["cases"]):
        raise ValueError("incomplete or duplicated three-way controls")

    observations = []
    for case in c["cases"]:
        if int(case["hard"]) <= 0:
            raise ValueError("the frozen mixed-policy comparison requires original hard clauses")
        answers = set()
        for arm in ("A", "C", "stay"):
            row = by_key[case["hash"], arm]
            if row["status"] not in warm_pairs.pilot.COMPLETED or (
                    row["status"] == "optimum" and row["verified_model"] != "yes"):
                raise ValueError(f"{case['hash']}: incomplete or unverified control")
            if row["status"] in PROVED:
                answers.add((row["status"], row["optimum"]))
            observations.append(dict(role=case["role"], family=case["family"], instance=case["instance"],
                hash=case["hash"], arm=arm, status=row["status"], optimum=row["optimum"],
                verified_model=row["verified_model"], wall_s=row["wall_s"], conflicts=row["conflicts"],
                checkpoint=row.get("prefix_match", ""), source_sha256=case["source_sha256"],
                binary_sha256=c["binary_sha256"], wall_limit_s=c["wall_limit_s"]))
        if len(answers) > 1:
            raise ValueError(f"{case['hash']}: arms disagree on the optimum")
    return observations, int(c["wall_limit_s"])


def score(rows, horizon, cutoff):
    results = []
    for split in ("all", "development", "held-out"):
        group = [r for r in rows if split == "all" or r["role"] == split]
        ids = {r["hash"] for r in group}
        censored = {r["hash"] for r in group if cutoff < horizon and r["status"] not in PROVED}
        known = ids - censored
        plain = {r["hash"]: r for r in group if r["arm"] == "A"}
        def capped(row):
            return min(float(row["wall_s"]), horizon) if row["status"] in PROVED else horizon
        def solved(row):
            return row["status"] in PROVED and float(row["wall_s"]) <= horizon
        for arm in ("A", "C", "stay"):
            sample = [r for r in group if r["arm"] == arm and r["hash"] in known]
            wins = [r for r in sample if solved(r) and not solved(plain[r["hash"]])]
            losses = [r for r in sample if not solved(r) and solved(plain[r["hash"]])]
            capped_wall = [capped(r) for r in sample]
            par2 = [capped(r) if solved(r) else 2 * horizon for r in sample]
            results.append(dict(split=split, horizon_s=horizon, arm=arm, roster=len(ids),
                known_all_arms=len(known), censored=len(censored), solved=sum(map(solved, sample)),
                unique_solves_vs_A=len(wins), lost_solves_vs_A=len(losses),
                mean_capped_s=round(fmean(capped_wall), 6) if sample else "",
                mean_par2_s=round(fmean(par2), 6) if sample else "",
                faster_over_10pct_vs_A=sum(capped(r) < 0.90 * capped(plain[r["hash"]]) for r in sample),
                slower_over_10pct_vs_A=sum(capped(r) > 1.10 * capped(plain[r["hash"]]) for r in sample)))
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("warm", type=Path)
    parser.add_argument("controls", type=Path)
    parser.add_argument("--output-prefix", type=Path, required=True)
    args = parser.parse_args()
    rows, cutoff = audit(args.warm, args.controls)
    summary = [r for h in dict.fromkeys((cutoff, HOUR)) for r in score(rows, h, cutoff)]
    for suffix, data in (("_runs.csv", rows), ("_metrics.csv", summary)):
        warm_pairs.publish(Path(str(args.output_prefix) + suffix), csv_text(data))


if __name__ == "__main__":
    main()
