#!/usr/bin/env python3
"""Instructions, cycles and memory of the profiled runs, from /usr/bin/time -l
(macOS). Run in solver/:

  python3 tools/analysis/t18_counters.py

Runs the Release build once per instance and configuration of t18_profile.py.
"""
import json
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from t18_profile import BASE, CONFIGS, DATA, INSTANCES, SOLVER  # noqa: E402

FIELDS = {"instructions": r"(\d+)\s+instructions retired", "cycles": r"(\d+)\s+cycles elapsed",
          "rss": r"(\d+)\s+maximum resident set size", "footprint": r"(\d+)\s+peak memory footprint"}


def main():
    print("| instance | configuration | nodes | instructions per node | cycles per node | IPC | peak footprint MB |")
    print("|---|---|---:|---:|---:|---:|---:|")
    for inst, (path, *extra) in INSTANCES.items():
        for config, flags in CONFIGS.items():
            cmd = ["/usr/bin/time", "-l", str(SOLVER / "build/release/accusolver"), *BASE, *flags, *extra, str(DATA / path)]
            run = subprocess.run(cmd, capture_output=True, text=True)
            st = next(json.loads(l[8:]) for l in run.stdout.splitlines() if l.startswith("c stats "))
            v = {k: int(re.search(p, run.stderr).group(1)) for k, p in FIELDS.items()}
            n = st["nodes"]
            print(f"| {inst} | {config} | {n:,} | {v['instructions'] / n:,.0f} | {v['cycles'] / n:,.0f} | "
                  f"{v['instructions'] / v['cycles']:.2f} | {v['footprint'] / 2**20:.1f} |", flush=True)


if __name__ == "__main__":
    main()
