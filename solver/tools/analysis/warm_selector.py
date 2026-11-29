#!/usr/bin/env python3
"""Fit a research-only one-hour activation policy from warm_pairs.py comparison CSVs.

    python3 solver/tools/analysis/warm_selector.py comparison.csv [other.csv ...]

Only the exact rostered cases can enter the analysis. Leave-one-development-family-out
validation chooses among always staying and greedy trees of depth at most two. Each leaf
balances families and must retain a positive gain after dropping its most favorable family.
Pairs where both arms finish in under one second contribute only to timing controls. Longer
runs supersede shorter paired runs from the same solver build and checkpoint configuration.
When every matched checkpoint in a split supplies original clause widths, variable counts
and open-branch observations, use their counts and rates. A split on a rate with a zero
denominator abstains. Archived comparisons keep their original features.
The held-out set stays sealed unless --evaluate-held-out is supplied. JSON goes to stdout.
"""
import argparse
from collections import Counter, defaultdict
import csv
from dataclasses import dataclass
import json
import math
from pathlib import Path
from statistics import fmean


ROSTER = Path(__file__).resolve().parents[2] / "results/warm_selector_family_roster.csv"
HOUR = 3600
MIN_TRAIN_SECONDS = 1.0
COUNTERS = ("conflicts", "decisions", "propagations", "starts", "incumbent", "strict_ub", "lb",
            "soft_conflicts", "lookaheads", "lookahead_successes", "lookahead_ticks", "hard", "soft",
            "candidates", "clauses", "units", "aux", "samples", "checked", "unknown", "unit", "broken", "reads")
OPEN = ("open_nodes", "open_samples", "open_checked", "open_unknown", "open_unit", "open_broken", "open_reads")
EXTRA_INPUTS = ("input_vars", "input_hard_widths", "input_soft_widths", *OPEN)
MODEL_FEATURES = frozenset((*COUNTERS, *OPEN, "input_vars", "clauses_per_variable", "hard_fraction",
    "hard_binary_fraction", "soft_unit_fraction", "soft_binary_fraction",
    "lookahead_ticks_per_conflict", "lookahead_success_fraction",
    *(prefix + rate for prefix in ("failed_", "open_") for rate in
      ("unknown_fraction", "unit_fraction", "broken_fraction", "reads_per_attempt"))))
PROVED = {"optimum", "unsat"}


@dataclass
class Case:
    family: str
    counters: dict
    stay: float
    activate: float

    @property
    def gain(self):
        return self.stay - self.activate


def read_csv(path):
    with path.open(newline="") as stream:
        return list(csv.DictReader(stream))


def hour_score(row):
    """Whole-run PAR2 with the longer common prefix charged to both continuations."""
    if row["status"] not in PROVED:
        if row["status"] not in {"cpu-limit", "wall-limit"}:
            raise ValueError("incomplete or invalid run")
        return 2 * HOUR if float(row["wall_limit_s"]) >= HOUR else None
    if row["status"] == "optimum" and row["verified_model"] != "yes":
        raise ValueError("unverified model")
    elapsed = (float(row["common_prefix_s"]) + float(row["suffix_wall_s"])
               if row["prefix_match"] == "yes" else float(row["wall_s"]))
    return elapsed if elapsed <= HOUR else 2 * HOUR


def checkpoint_features(a, b):
    names = ("fingerprint", *COUNTERS, *EXTRA_INPUTS)
    if not a["checkpoint_fingerprint"] or any(a.get("checkpoint_" + k, "") != b.get("checkpoint_" + k, "")
                                              for k in names):
        raise ValueError(f"{a['hash']}: checkpoint mismatch")
    event = {k: json.loads(a["checkpoint_" + k]) for k in (*COUNTERS, *EXTRA_INPUTS)
             if a.get("checkpoint_" + k, "") != ""}
    return decision_features(event)


def decision_features(event):
    """Build the exact same features from a native JSON checkpoint for training or live use."""
    if not isinstance(event, dict) or any(type(event.get(k)) is not int for k in COUNTERS):
        raise ValueError("missing or invalid checkpoint counter")
    features = {k: event[k] for k in COUNTERS}
    if any(event.get(k) is None for k in EXTRA_INPUTS):
        return features
    for name in ("input_vars", *OPEN):
        if type(event[name]) is not int or event[name] < 0:
            raise ValueError(f"invalid checkpoint counter {name}")
        features[name] = event[name]
    hard, soft = event["input_hard_widths"], event["input_soft_widths"]
    if any(not isinstance(widths, list) or len(widths) != 11 or
           any(type(count) is not int or count < 0 for count in widths) for widths in (hard, soft)):
        raise ValueError("invalid original clause-width histogram")
    hard_count, soft_count = sum(hard), sum(soft)
    clauses = hard_count + soft_count
    def rate(numerator, denominator):
        return numerator / denominator if denominator else None
    features.update(clauses_per_variable=rate(clauses, features["input_vars"]),
                    hard_fraction=rate(hard_count, clauses),
                    hard_binary_fraction=rate(hard[2], hard_count),
                    soft_unit_fraction=rate(soft[1], soft_count),
                    soft_binary_fraction=rate(soft[2], soft_count),
                    lookahead_ticks_per_conflict=rate(features["lookahead_ticks"], features["conflicts"]),
                    lookahead_success_fraction=rate(features["lookahead_successes"], features["lookaheads"]))
    # Each check concerns a sampled dormant clause. Unknown clauses have no observed unit/broken status.
    for raw, label in (("", "failed_"), ("open_", "open_")):
        checked = features[raw + "checked"]
        unknown = features[raw + "unknown"]
        attempted = checked + unknown
        features[label + "unknown_fraction"] = rate(unknown, attempted)
        features[label + "unit_fraction"] = rate(features[raw + "unit"], checked)
        features[label + "broken_fraction"] = rate(features[raw + "broken"], checked)
        features[label + "reads_per_attempt"] = rate(features[raw + "reads"], attempted)
    return features


def observations(roster, rows, roles):
    cases = {r["hash"]: r for r in roster}
    if len(cases) != len(roster):
        raise ValueError("duplicate roster hash")
    family_roles = {(r["family"], r["role"]) for r in roster}
    if len({fam for fam, _ in family_roles}) != len(family_roles):
        raise ValueError("one family appears in both splits")
    if any(role not in {"development", "held-out"} for _, role in family_roles):
        raise ValueError("unknown roster role")

    experiments = defaultdict(dict)
    settings = set()
    for row in rows:
        digest = row["hash"]
        if digest not in cases:
            raise ValueError(f"{digest} is outside the frozen roster")
        case = cases[digest]
        if case["role"] not in roles:
            continue
        if row["family"] != case["family"]:
            raise ValueError(f"{digest}: family disagrees with roster")
        settings.add((row["binary_sha256"], row["checkpoint_conflict_threshold"]))
        key = (digest, float(row["wall_limit_s"]), row["raw_dir"])
        if row["arm"] in experiments[key]:
            raise ValueError(f"{digest}: duplicate arm from the same experiment")
        experiments[key][row["arm"]] = row
    if len(settings) > 1:
        raise ValueError("mixed solver builds or checkpoint thresholds")
    # A full-hour follow-up replaces the entire short pair. Never splice arms across repeats.
    pairs = defaultdict(dict)
    for (digest, limit, _), pair in experiments.items():
        if set(pair) != {"stay", "activate"}:
            raise ValueError(f"{digest}: missing paired continuation")
        if limit in pairs[digest]:
            raise ValueError(f"{digest}: repeated measurements at the same cutoff require separate analysis")
        pairs[digest][limit] = pair

    labelled = {role: [] for role in roles}
    counts = {role: Counter() for role in roles}
    complete_features = dict.fromkeys(roles, True)
    for digest, case in cases.items():
        role = case["role"]
        if role not in roles:
            continue
        count = counts[role]
        count["roster"] += 1
        if digest not in pairs:
            count["unmeasured"] += 1
            continue
        pair = pairs[digest][max(pairs[digest])]
        a, b = pair["stay"], pair["activate"]
        if a["prefix_match"] != b["prefix_match"] or a["wall_limit_s"] != b["wall_limit_s"]:
            raise ValueError(f"{digest}: inconsistent paired settings")
        counters = {}
        if a["prefix_match"] == "yes":
            counters = checkpoint_features(a, b)
            if "input_vars" not in counters:
                complete_features[role] = False
            if counters["candidates"] == 0:
                count["zero_candidates"] += 1
        elif a["prefix_match"] == "unreached":
            count["no_checkpoint"] += 1
        elif a["prefix_match"] == "censored":
            count["censored_prefix"] += 1
            continue
        else:
            raise ValueError(f"{digest}: unknown checkpoint status")
        if a["status"] in PROVED and b["status"] in PROVED:
            if (a["status"], a["optimum"]) != (b["status"], b["optimum"]):
                raise ValueError(f"{digest}: inconsistent proved answers")
        scores = [hour_score(r) for r in (a, b)]
        if None in scores:
            count["censored_target"] += 1
            continue
        labelled[role].append(Case(case["family"], counters, *scores))
        count["known_target"] += 1
        if counters.get("candidates", 0) > 0:
            count["eligible_known_target"] += 1
            if max(scores) < MIN_TRAIN_SECONDS:
                count["subsecond_eligible_pair"] += 1
    # Select the schema within each split using all matched checkpoints, even censored targets.
    # Opening a held-out split therefore cannot change a development fit.
    for role in roles:
        if not complete_features[role]:
            for case in labelled[role]:
                case.counters = {k: v for k, v in case.counters.items() if k in COUNTERS}
    return labelled, counts


def family_means(cases, values):
    groups = defaultdict(list)
    for case, value in zip(cases, values):
        groups[case.family].append(value)
    return [fmean(group) for group in groups.values()]


def leaf(cases):
    gains = family_means(cases, [c.gain for c in cases])
    worst = fmean(sorted(gains)[:-1]) if len(gains) >= 2 else None
    return {"action": "activate" if len(gains) >= 3 and worst > 0 else "stay",
            "training_families": len(gains), "training_instances": len(cases),
            "mean_family_gain_s": fmean(gains) if gains else None, "worst_leave_one_family_out_s": worst}


def predict(tree, case):
    return choose_action(tree, case.counters)


def choose_action(tree, features):
    if features.get("candidates", 0) <= 0:
        return "stay"
    while "counter" in tree:
        value = features.get(tree["counter"])
        if value is None:
            return "stay"
        tree = tree["left"] if value <= tree["le"] else tree["right"]
    return tree["action"]


def read_model(path):
    """Load a raw tree or the JSON report emitted by this fitter."""
    payload = json.loads(path.read_text())
    tree = payload.get("tree", payload) if isinstance(payload, dict) else payload
    def validate(node, depth):
        if not isinstance(node, dict):
            raise ValueError("invalid model node")
        if "action" in node:
            allowed = {"action", "training_families", "training_instances",
                       "mean_family_gain_s", "worst_leave_one_family_out_s"}
            if node["action"] not in ("stay", "activate") or not node.keys() <= allowed:
                raise ValueError("invalid model leaf")
            return
        if (depth >= 2 or set(node) != {"counter", "le", "left", "right"} or
                not isinstance(node["counter"], str) or node["counter"] not in MODEL_FEATURES):
            raise ValueError("invalid model split, feature, or depth")
        threshold = node["le"]
        if type(threshold) not in (int, float) or (isinstance(threshold, float) and not math.isfinite(threshold)):
            raise ValueError("model threshold must be a finite number")
        validate(node["left"], depth + 1)
        validate(node["right"], depth + 1)
    validate(tree, 0)
    return tree


def policy_score(cases, actions):
    gains = [c.gain if a == "activate" else 0.0 for c, a in zip(cases, actions)]
    solves = [int(c.activate <= HOUR) - int(c.stay <= HOUR) if a == "activate" else 0
              for c, a in zip(cases, actions)]
    return fmean(family_means(cases, gains)), sum(solves)


def fit(cases, depth):
    tree = leaf(cases)
    if depth == 0 or tree["training_families"] < 3:
        return tree
    best = policy_score(cases, [tree["action"]] * len(cases))
    split = None
    for counter in cases[0].counters:
        values = [c.counters[counter] for c in cases]
        for cutoff in sorted({v for v in values if v is not None})[:-1]:
            left = [c for c, v in zip(cases, values) if v is not None and v <= cutoff]
            right = [c for c, v in zip(cases, values) if v is not None and v > cutoff]
            children = leaf(left), leaf(right)
            actions = [children[int(v > cutoff)]["action"] if v is not None else "stay" for v in values]
            score = policy_score(cases, actions)
            if score > best:
                split = counter, cutoff, left, right
                best = score
    if split is None:
        return tree
    counter, cutoff, left, right = split
    return {"counter": counter, "le": cutoff, "left": fit(left, depth - 1), "right": fit(right, depth - 1)}


def training_cases(cases):
    return [c for c in cases if c.counters.get("candidates", 0) > 0 and
            max(c.stay, c.activate) >= MIN_TRAIN_SECONDS]


def select(cases):
    eligible = training_cases(cases)
    folds = sorted({c.family for c in eligible})
    best = (0.0, 0)
    selected = None
    scores = []
    for depth in range(3):
        held_back, actions = [], []
        for family in folds:
            train = [c for c in eligible if c.family != family]
            test = [c for c in eligible if c.family == family]
            tree = fit(train, depth)
            held_back.extend(test)
            actions.extend(predict(tree, c) for c in test)
        gain, solves = policy_score(held_back, actions) if held_back else (0.0, 0)
        scores.append({"max_depth": depth, "family_par2_gain_s": gain, "net_solves": solves})
        if gain > 0 and solves >= 0 and (gain, solves) > best:
            selected, best = depth, (gain, solves)
    tree = {"action": "stay"} if selected is None else fit(eligible, selected)
    return tree, selected, scores


def evaluate(cases, actions):
    policies = {}
    for name in ("stay", "activate", "selector"):
        values = [getattr(c, a if name == "selector" else name) for c, a in zip(cases, actions)]
        gains = [c.stay - value for c, value in zip(cases, values)]
        capped = [min(HOUR, value) for value in values]
        policies[name] = {
            "solved": sum(v <= HOUR for v in values),
            "unique_vs_stay": sum(c.stay > HOUR >= v for c, v in zip(cases, values)),
            "lost_vs_stay": sum(c.stay <= HOUR < v for c, v in zip(cases, values)),
            "mean_par2_s": fmean(values) if values else None,
            "mean_capped_s": fmean(capped) if values else None,
            "mean_family_par2_gain_s": fmean(family_means(cases, gains)) if values else None,
            "faster_over_10pct": sum(v < 0.90 * min(HOUR, c.stay) for c, v in zip(cases, capped)),
            "slower_over_10pct": sum(v > 1.10 * min(HOUR, c.stay) for c, v in zip(cases, capped)),
        }
    return policies


def development_actions(cases, depth):
    if depth is None:
        return ["stay"] * len(cases)
    train = training_cases(cases)
    trees = {family: fit([c for c in train if c.family != family], depth)
             for family in {c.family for c in cases}}
    return [predict(trees[c.family], c) for c in cases]


def save_metrics(path, splits, counts):
    columns = ("roster", "unmeasured", "no_checkpoint", "zero_candidates", "censored_prefix",
               "censored_target", "known_target", "eligible_known_target", "subsecond_eligible_pair")
    rows = [dict(split=role, policy=name, **{k: counts[role][k] for k in columns}, **metrics)
            for role, policies in splits.items() for name, metrics in policies.items()]
    with path.open("x", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("comparison", type=Path, nargs="+", help="verified comparison CSV(s) from warm_pairs.py")
    parser.add_argument("--roster", type=Path, default=ROSTER)
    parser.add_argument("--evaluate-held-out", action="store_true", help="also score the reserved families")
    parser.add_argument("--metrics-csv", type=Path, help="publish a new table of split-level controls and coverage")
    args = parser.parse_args()
    roles = ("development", "held-out") if args.evaluate_held_out else ("development",)
    try:
        rows = [row for path in args.comparison for row in read_csv(path)]
        labelled, counts = observations(read_csv(args.roster), rows, roles)
        tree, depth, scores = select(labelled["development"])
        dev = labelled["development"]
        train = training_cases(dev)
        splits = {"development": evaluate(dev, development_actions(dev, depth))}
        report = {"deployment": "research only", "coverage": counts, "development_cross_validation": scores,
                  "training_features": list(train[0].counters) if train else [],
                  "training_instances": len(train), "training_families": len({c.family for c in train}),
                  "min_training_runtime_s": MIN_TRAIN_SECONDS, "selected_max_depth": depth, "tree": tree,
                  "development_out_of_fold_known_targets_only": splits["development"]}
        if args.evaluate_held_out:
            held = labelled["held-out"]
            splits["held-out"] = evaluate(held, [predict(tree, c) for c in held])
            report["held_out_known_targets_only"] = splits["held-out"]
        if args.metrics_csv:
            save_metrics(args.metrics_csv, splits, counts)
        print(json.dumps(report, indent=2, allow_nan=False))
    except (KeyError, OSError, ValueError) as exc:
        parser.exit(2, f"warm_selector: {exc}\n")


if __name__ == "__main__":
    main()
