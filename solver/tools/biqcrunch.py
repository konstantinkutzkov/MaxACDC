#!/usr/bin/env python3
"""Runs BiqCrunch on a Max-Cut edge list and prints the result in the format
of the MaxSAT Evaluations, for the experiment runner (T20).

  biqcrunch.py BIQCRUNCH_DIR [--param NAME] instance

BIQCRUNCH_DIR is the BiqCrunch folder with problems/ and tools/; a relative
path is relative to solver/. NAME is a parameter file in
problems/max-cut/ (default biq_crunch.param; biq_crunch.param.ising is the
one for spin glasses). The edge list is converted with BiqCrunch's
tools/mc2bc.py in a temporary folder.

Each better cut that BiqCrunch reports becomes an "o" line with the cost of
the Max 2-SAT encoding of data/README.md, W+ - cut, where W+ is the total
positive edge weight. "s OPTIMUM FOUND" follows when BiqCrunch finishes. On
SIGTERM the wrapper stops BiqCrunch and prints "s UNKNOWN". BiqCrunch's own
lines are kept as comments. It writes to a pseudo-terminal, so that it prints
each line at once instead of buffering it.
"""

import os
import pty
import re
import signal
import subprocess
import sys
import tempfile
from pathlib import Path

from wcnf import read

SOLVER_DIR = Path(__file__).resolve().parents[1]
FEASIBLE = re.compile(r"Feasible solution (-?\d+)")
MAXIMUM = re.compile(r"Maximum value = (-?\d+)")


def main(argv: list[str]) -> int:
    args = list(argv)
    param = "biq_crunch.param"
    if "--param" in args:
        i = args.index("--param")
        param = args[i + 1]
        del args[i:i + 2]
    if len(args) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    home = Path(args[0]) if os.path.isabs(args[0]) else SOLVER_DIR / args[0]
    problem = home / "problems" / "max-cut"
    instance = Path(args[1]).resolve()
    inst = read(str(instance), "maxcut")
    w_plus = inst.total_soft_weight() - inst.cut_offset

    with tempfile.TemporaryDirectory() as tmp:
        bc = Path(tmp) / "instance.bc"
        with open(bc, "w") as f:
            subprocess.run([sys.executable, str(home / "tools" / "mc2bc.py"), str(instance)], stdout=f, check=True)
        master, slave = pty.openpty()
        proc = subprocess.Popen([str(problem / "biqcrunch"), bc.name, str(problem / param)], cwd=tmp,
                                stdin=subprocess.DEVNULL, stdout=slave, stderr=slave)
        os.close(slave)

        def stop(*_) -> None:
            proc.kill()
            print("s UNKNOWN", flush=True)
            sys.exit(0)

        signal.signal(signal.SIGTERM, stop)
        best = optimum = None
        pending = b""
        while True:
            try:
                chunk = os.read(master, 4096)
            except OSError:  # EIO once BiqCrunch has closed the terminal
                break
            if not chunk:
                break
            *lines, pending = (pending + chunk).split(b"\n")
            for raw in lines:
                line = raw.decode(errors="replace").strip()
                print(f"c {line}")
                found = FEASIBLE.search(line)
                if found and (best is None or int(found.group(1)) > best):
                    best = int(found.group(1))
                    print(f"o {w_plus - best}", flush=True)
                final = MAXIMUM.search(line)
                if final:
                    optimum = int(final.group(1))
        proc.wait()

    if optimum is None:
        print("s UNKNOWN")
        return 0
    if best is None or optimum > best:
        print(f"o {w_plus - optimum}")
    print("s OPTIMUM FOUND")
    return 30


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
