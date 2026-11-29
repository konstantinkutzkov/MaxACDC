#!/usr/bin/env python3
"""Compare staying plain with activating at the same deterministic search checkpoint.

The default roster is railway SingleDay_2 and the IHS pilot instance. Each process
replays the original prefix; each instance runs the two arms sequentially, reversing
the order on alternate instances. The solver's checkpoint fingerprint and counters
must agree before either continuation is used as a paired observation. Each gets an
hour from process launch. The paired score also charges both arms the longer observed
prefix, giving them an equal remaining wall budget. Checkpoint wall time comes from
the native solver. Process launch/shutdown overhead stays in the measured wall time.

Example from the repository root:
  python3 -I solver/tools/analysis/warm_pairs.py --out solver/results/raw/warm_activation_pilot \
      --summary solver/results/warm_activation_pilot.csv

Reusing --out resumes the frozen experiment. Change --manifest and repeat --instance
to select different cases, or supply a separate manifest without --instance to run all.
Use --summarize-only to add new comparison columns to completed results from raw logs.
"""
import argparse
import csv
import io
import json
from pathlib import Path
import re
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import abc_hour as pilot


PILOT_MANIFEST = pilot.dev.SOLVER / "results/abc_hour_pilot_01_instances.csv"
DEFAULT_CASES = ("SingleDay_2", "ihs-5f89487e22")
ORDERS = (("stay", "activate"), ("activate", "stay"))
CHECKPOINT_FIELDS = ("fingerprint", "conflicts", "decisions", "propagations", "starts",
                     "incumbent", "strict_ub", "lb", "soft_conflicts", "lookaheads",
                     "lookahead_successes", "lookahead_ticks", "hard", "soft", "candidates",
                     "clauses", "units", "aux", "samples", "checked", "unknown", "unit", "broken", "reads")
OPTIONAL_CHECKPOINT_FIELDS = ("open_nodes", "open_samples", "open_checked", "open_unknown", "open_unit", "open_broken",
                              "open_reads", "input_vars", "input_hard_widths", "input_soft_widths")
ACTIVATION_FIELDS = ("clauses", "units", "aux", "remapped", "eliminated", "satisfied",
                     "aux_skipped", "conflict", "seconds")
METRICS = ("prefix_wall_s", "suffix_wall_s", "common_prefix_s", "common_suffix_limit_s",
           "common_total_s", "common_status", "common_par2_s")


def read_events(path, optimum=""):
    events = {}
    candidate_conflicts = None
    with path.open(errors="replace") as source:
        for line in source:
            if line.startswith("c UB="):
                counter = re.match(r"c UB=\d+ succs, confls=(\d+),", line)
                candidate_conflicts = int(counter[1]) if counter else None
            elif line.startswith("o "):
                if line.strip() == f"o {optimum}":
                    events.setdefault("first_optimum_conflicts", candidate_conflicts)
                candidate_conflicts = None
            elif line.strip() and not line.startswith(("c nbHardens ", "c quasiC:", "c ttl#Cnfls ")):
                candidate_conflicts = None
            for name in ("acdc-warm-checkpoint", "acdc-activation"):
                prefix = f"c {name} "
                if line.startswith(prefix):
                    if name in events:
                        raise ValueError(f"duplicate {name} in {path}")
                    events[name] = json.loads(line[len(prefix):])
    return events


def summarize(out):
    config = json.loads((out / "config.json").read_text())
    limit = float(config["wall_limit_s"])
    with (out / "runs.csv").open(newline="") as source:
        runs = list(csv.DictReader(source))
    by_case = {(r["hash"], r["arm"]): r for r in runs}
    if len(by_case) != len(runs):
        raise ValueError("duplicate run records")
    measurements = []
    for case in config["cases"]:
        digest = case["hash"]
        pair = [by_case[digest, arm] for arm in ("stay", "activate")]
        if any(r["status"] not in pilot.COMPLETED or
               (r["status"] == "optimum" and r["verified_model"] != "yes") for r in pair):
            raise ValueError(f"{digest}: incomplete run or unverified answer")
        answers = {(r["status"], r["optimum"]) for r in pair if r["status"] in ("optimum", "unsat")}
        if len(answers) > 1:
            raise ValueError(f"{digest}: different proven answers")
        events = [read_events(out / r["log"], r["optimum"]) for r in pair]
        checkpoints = [e.get("acdc-warm-checkpoint") for e in events]
        for cp in checkpoints:
            if cp is not None:
                fingerprint = cp.get("fingerprint")
                if not isinstance(fingerprint, str) or not re.fullmatch(r"[0-9a-fA-F]+", fingerprint):
                    raise ValueError(f"{digest}: checkpoint lacks a state fingerprint")
        matched = all(checkpoints)
        if matched:
            match_status = "yes"
        elif any(checkpoints):
            missing_arm = checkpoints.index(None)
            if pair[missing_arm]["status"] not in ("wall-limit", "cpu-limit"):
                raise ValueError(f"{digest}: one solver finished without reaching the other's checkpoint")
            match_status = "censored"
        else:
            match_status = "unreached"
        if "acdc-activation" in events[0]:
            raise ValueError(f"{digest}: stay arm reported activation")
        if ("acdc-activation" in events[1] and not checkpoints[1]) or (
                checkpoints[1] and "acdc-activation" not in events[1] and
                pair[1]["status"] not in ("wall-limit", "cpu-limit")):
            raise ValueError(f"{digest}: activate arm has an inconsistent event record")
        if matched:
            for key in CHECKPOINT_FIELDS:
                if checkpoints[0][key] != checkpoints[1][key]:
                    raise ValueError(f"{digest}: prefix mismatch in {key}")
            for key in OPTIONAL_CHECKPOINT_FIELDS:
                if checkpoints[0].get(key) != checkpoints[1].get(key):
                    raise ValueError(f"{digest}: prefix mismatch in {key}")
            common_prefix = max(float(cp["seconds"]) for cp in checkpoints)
        for r, cp, event in zip(pair, checkpoints, events):
            activation = event.get("acdc-activation", {})
            row = {key: r[key] for key in ("family", "role", "instance", "hash", "arm", "status", "wall_s",
                    "cpu_user_s", "cpu_system_s", "optimum", "incumbent", "lower_bound",
                    "verified_model", "conflicts", "log")}
            first = event.get("first_optimum_conflicts")
            row["first_optimum_conflicts"] = "" if first is None else first
            row["incumbent_to_proof_conflicts"] = (int(r["conflicts"]) - first
                                                  if first is not None and r["conflicts"] else "")
            flags = config["arms"][r["arm"]]
            threshold = next(flag.split("=", 1)[1] for flag in flags if flag.startswith("-acdc-warm-conflicts="))
            row.update(binary_sha256=config["binary_sha256"], wall_limit_s=limit,
                       checkpoint_conflict_threshold=threshold, prefix_match=match_status, raw_dir=out.name)
            row.update({f"checkpoint_{k}": cp[k] if cp else "" for k in CHECKPOINT_FIELDS})
            for key in OPTIONAL_CHECKPOINT_FIELDS:
                value = cp.get(key, "") if cp else ""
                row[f"checkpoint_{key}"] = json.dumps(value) if isinstance(value, list) else value
            for key in ("collection_cpu_s", "observation_cpu_s", "fingerprint_cpu_s"):
                row[key] = cp.get(key, "") if cp else ""
            row.update({f"activation_{k}": activation[k] if activation else "" for k in ACTIVATION_FIELDS})
            row.update(dict.fromkeys(METRICS, ""))
            if cp:
                prefix_s = float(cp["seconds"])
                total_s = float(r["wall_s"])
                if not 0 <= prefix_s <= total_s:
                    raise ValueError(f"{digest}: checkpoint time lies outside process runtime")
                suffix_s = total_s - prefix_s
                row.update(prefix_wall_s=prefix_s, suffix_wall_s=round(suffix_s, 6))
            if matched:
                suffix_limit = max(0.0, limit - common_prefix)
                solved = r["status"] in ("optimum", "unsat") and suffix_s <= suffix_limit
                row.update(common_prefix_s=common_prefix, common_suffix_limit_s=round(suffix_limit, 6),
                           common_total_s=round(common_prefix + suffix_s, 6) if solved else limit,
                           common_status=r["status"] if solved else "timeout",
                           common_par2_s=round(common_prefix + suffix_s, 6) if solved else 2 * limit)
            measurements.append(row)
    stream = io.StringIO(newline="")
    writer = csv.DictWriter(stream, fieldnames=measurements[0], lineterminator="\n")
    writer.writeheader()
    writer.writerows(measurements)
    return stream.getvalue()


def additive_update(previous, current):
    old = csv.DictReader(io.StringIO(previous))
    new = csv.DictReader(io.StringIO(current))
    if not {"hash", "arm"}.issubset(old.fieldnames or ()) or not set(old.fieldnames) < set(new.fieldnames):
        return False
    old_rows = list(old)
    new_rows = list(new)
    if len(old_rows) != len(new_rows):
        return False
    return all(all(a[k] == b[k] for k in old.fieldnames) for a, b in zip(old_rows, new_rows))


def publish(path, contents, *, allow_extension=False):
    if path.exists():
        previous = path.read_text()
        if previous == contents:
            return
        if not allow_extension or not additive_update(previous, contents):
            raise ValueError(f"refusing to replace a different published comparison at {path}")
    path.parent.mkdir(parents=True, exist_ok=True)
    pilot.atomic_text(path, contents)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", type=Path)
    parser.add_argument("--instance", action="append", help="exact instance name or catalogue hash (repeatable)")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--summary", type=Path, help="publish an additional copy of the verified comparison")
    parser.add_argument("--summarize-only", action="store_true", help="regenerate from completed logs without launching solvers")
    parser.add_argument("--binary", type=Path, default=pilot.dev.SOLVER / "maxacdc/code/simp/maxacdc_release")
    parser.add_argument("--limit", type=int, default=3600)
    parser.add_argument("--jobs", type=int, choices=(1, 2), default=2)
    parser.add_argument("--checkpoint-conflicts", type=int, default=0)
    args = parser.parse_args()
    if args.limit <= 0 or args.checkpoint_conflicts < 0:
        parser.error("limit must be positive and checkpoint-conflicts nonnegative")
    if not args.summarize_only:
        cases = args.instance or (() if args.manifest is not None else DEFAULT_CASES)
        args.manifest = args.manifest or PILOT_MANIFEST
        flags = [*pilot.ARMS["C"], "-no-acdc-low-degree", f"-acdc-warm-conflicts={args.checkpoint_conflicts}"]
        option = "-acdc-warm-fingerprint"
        config = args.out / "config.json"
        if config.exists():
            use_option = option in json.loads(config.read_text())["arms"]["stay"]
        else:
            binary = args.out / "maxacdc_release"
            if not binary.exists():
                binary = args.binary
            help_text = subprocess.run([str(binary.resolve()), "--help"], capture_output=True, timeout=10)
            use_option = option.encode() in help_text.stdout + help_text.stderr
        if use_option:
            flags.append(option)
        arms = {name: [*flags, f"-acdc-warm={i}"] for i, name in enumerate(("stay", "activate"), 1)}
        pilot.run_locked(args, arms=arms, orders=ORDERS, instances=cases)
    contents = summarize(args.out)
    publish(args.out / "comparison.csv", contents, allow_extension=args.summarize_only)
    if args.summary:
        publish(args.summary, contents, allow_extension=args.summarize_only)
    print(f"Verified comparison: {args.out / 'comparison.csv'}")


if __name__ == "__main__":
    main()
