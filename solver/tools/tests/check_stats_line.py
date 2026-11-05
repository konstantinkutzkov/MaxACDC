#!/usr/bin/env python3
"""Runs AccuSolver on an instance and checks its "c stats" JSON line.

  check_stats_line.py <accusolver> <instance> [AccuSolver options]

The line must parse as JSON and carry the fields that the experiment runner
(T16) reads, with consistent values. Exits with 0 if it does, 1 otherwise.
"""

import json
import subprocess
import sys

REQUIRED = ["solver", "version", "commit", "build", "instance", "options", "vars", "clauses", "hard",
            "status", "time_limit_reached", "time", "time_search", "time_ub", "time_propagate", "nodes",
            "internal", "prunes_hard", "prunes_constraint", "prunes_sum", "prunes_ub", "prunes_subsets",
            "improvements", "forced", "forced_constraint", "subsets", "max_depth", "constraints",
            "skipped_hard", "skipped_satisfied", "progress"]


def main() -> int:
    solver, instance, *options = sys.argv[1:]
    out = subprocess.run([solver, *options, instance], capture_output=True, text=True, check=True).stdout
    lines = [line for line in out.splitlines() if line.startswith("c stats ")]
    if len(lines) != 1:
        print(f"FAIL: expected one 'c stats' line, found {len(lines)}")
        return 1
    stats = json.loads(lines[0][len("c stats "):])
    errors = [f"missing field {key}" for key in REQUIRED if key not in stats]
    if not errors and stats["time_limit_reached"]:
        # The search stopped early: only part of the space is closed.
        if stats["status"] != "UNKNOWN":
            errors.append(f"status {stats['status']} at the time limit")
        if not 0.0 <= stats["progress"] < 1.0:
            errors.append(f"progress {stats['progress']} at the time limit")
    elif not errors:
        terminal = (stats["prunes_hard"] + stats["prunes_constraint"] + stats["prunes_sum"] +
                    stats["prunes_ub"] + stats["prunes_subsets"] + stats["improvements"])
        if terminal != stats["internal"] + 1 or stats["nodes"] != stats["internal"] + terminal:
            errors.append("node counts are inconsistent")
        if abs(stats["progress"] - 1.0) > 1e-9:
            errors.append(f"progress {stats['progress']} at the end")
    if not errors:
        if stats["status"] == "OPTIMUM FOUND" and "score" not in stats:
            errors.append("an optimum without a score")
        if stats["build"] not in ("Release", "Debug"):
            errors.append(f"unexpected build {stats['build']}")
    if errors:
        print("FAIL: " + "; ".join(errors))
        return 1
    print(f"OK: {stats['status']}, score {stats.get('score')}, {stats['nodes']} nodes, commit {stats['commit']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
