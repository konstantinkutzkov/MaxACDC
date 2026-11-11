#!/usr/bin/env python3
"""Differential test: each configuration against a reference, on random instances
too large for brute force.

  python3 tools/diff_fuzz.py --solver maxacdc/code/simp/maxacdc \\
      --configs tools/fuzz_configs_maxacdc.txt [--count 200] [--max-vars 60] [--seed 1] [--max2sat] [--jobs 3]

The exactness harness (fuzz.py) compares the solver with brute force, which limits
it to about 20 variables. Here every instance has up to --max-vars variables, and
the optimum that each configuration finds must equal the one of the reference
configuration (default: no switches, the unchanged solver). Instances are drawn as
fuzz.py draws them, from random.Random(seed * 1000003 + i), with unit weights.
All runs use -rnd-seed=1. A configuration fails if its exit code or its last
"o" line differs from the reference's, or if the run aborts; an instance that the
reference does not solve within --timeout is skipped, and a configuration that
times out where the reference did not is reported separately. Exit code 1 if
any configuration fails. With --save-dir, a failing instance is saved there.
"""

from __future__ import annotations

import argparse
import random
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import fuzz  # noqa: E402


def solve(solver: list[str], config: str, path: Path, timeout: float):
    """(exit code, last o line) of one run, or None after the timeout."""
    try:
        p = subprocess.run([*solver, *config.split(), "-rnd-seed=1", str(path)],
                           capture_output=True, text=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        return None
    o = re.findall(r"^o (\d+)", p.stdout, re.M)
    return p.returncode, (o[-1] if o else None), p.stderr.strip()[-120:]


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--solver", required=True, help="the solver command")
    ap.add_argument("--configs", type=Path, required=True, help="a configurations file, as for fuzz.py")
    ap.add_argument("--reference", default="", help="the reference configuration's switches (default: none)")
    ap.add_argument("--count", type=int, default=200)
    ap.add_argument("--max-vars", type=int, default=60)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--max2sat", action="store_true", help="draw Max 2-SAT as fuzz.py --max2sat does")
    ap.add_argument("--jobs", type=int, default=3)
    ap.add_argument("--timeout", type=float, default=30.0, help="seconds per run")
    ap.add_argument("--save-dir", type=Path, help="where to save a failing instance")
    args = ap.parse_args(argv)
    solver = args.solver.split()
    configs = fuzz.load_configs(args.configs)

    def one(i: int):
        rng = random.Random(args.seed * 1000003 + i)
        inst = fuzz.random_instance(rng, args.max_vars, True, args.max2sat)
        text = fuzz.instance_text(inst)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "i.wcnf"
            path.write_text(text)
            ref = solve(solver, args.reference, path, args.timeout)
            if ref is None:
                return i, "skipped", [], text
            bad = []
            for c in configs:
                r = solve(solver, c, path, args.timeout)
                if r is None:
                    bad.append((c, "timeout"))
                elif r[:2] != ref[:2]:
                    bad.append((c, f"exit {r[0]}, o {r[1]}, against exit {ref[0]}, o {ref[1]}. {r[2]}"))
            return i, "bad" if bad else "ok", bad, text

    with ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(one, range(args.count)))
    ok = sum(r[1] == "ok" for r in results)
    skipped = sum(r[1] == "skipped" for r in results)
    bad = [r for r in results if r[1] == "bad"]
    print(f"diff_fuzz: {args.count} instances up to {args.max_vars} variables (seed {args.seed}) x {len(configs)} "
          f"configurations: {ok} agree, {len(bad)} fail, {skipped} skipped")
    for i, _, failures, text in bad:
        for config, message in failures:
            print(f"FAIL instance {i}, configuration '{config}': {message}")
        if args.save_dir:
            args.save_dir.mkdir(parents=True, exist_ok=True)
            (args.save_dir / f"diff-s{args.seed}-i{i}.wcnf").write_text(text)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
