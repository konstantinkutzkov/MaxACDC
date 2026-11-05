#!/usr/bin/env python3
"""The profiles of the T18 section in notes/results.md (macOS). Run in solver/:

  cmake -S . -B build/profile -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS="-g -fno-omit-frame-pointer"
  cmake -S . -B build/profile-noinline -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_CXX_FLAGS="-g -fno-omit-frame-pointer -fno-inline-functions"
  cmake --build build/profile --target AccuSolver; cmake --build build/profile-noinline --target AccuSolver
  python3 tools/analysis/t18_profile.py OUTDIR

Runs every instance under every configuration and binary, attaches
/usr/bin/sample 0.5 s after the start (attaching during dyld stalls the
process) and samples every millisecond until the run ends. Writes
OUTDIR/NAME.txt (the sample report) and OUTDIR/NAME.out (AccuSolver's output);
t18_profile_parts.py reads them.
"""
import subprocess
import sys
import time
from pathlib import Path

SOLVER = Path(__file__).resolve().parents[2]
DATA = SOLVER.parent / "data"
BASE = ["--ls", "--value=jw", "--ub=failed"]
CONFIGS = {
    "failed": [],
    "failed-cv": ["--prune"],
    "failed-full": ["--prune", "--propagate", "--sum-check"],
}
INSTANCES = {
    "unbiased-s1": ["generated/paper-unbiased/paper-unbiased_s1.wcnf"],
    "sbm-s1": ["generated/maxcut-sbm/maxcut-sbm_s1.mc", "--format=maxcut"],
    "sanr400": ["mse/maxcut/maxsat_instances/master_set/unweighted/maxcut/dimacs_mod/sanr400_0.5.clq.wcnf"],
    "gnp-d10-s1": ["generated/gnp-d10/gnp-d10_s1.wcnf"],
}
BINARIES = {"inline": "build/profile/accusolver", "noinline": "build/profile-noinline/accusolver"}


def main():
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    for inst, (path, *extra) in INSTANCES.items():
        for config, flags in CONFIGS.items():
            for build, binary in BINARIES.items():
                name = f"{inst}__{config}__{build}"
                with open(out / f"{name}.out", "w") as f:
                    proc = subprocess.Popen([str(SOLVER / binary), *BASE, *flags, *extra, str(DATA / path)],
                                            stdout=f, stderr=subprocess.STDOUT)
                    time.sleep(0.5)
                    subprocess.run(["sample", str(proc.pid), "120", "-mayDie", "-file", str(out / f"{name}.txt")],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                    proc.wait()
                print(name, "done", flush=True)


if __name__ == "__main__":
    main()
