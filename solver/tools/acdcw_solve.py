#!/usr/bin/env python3
"""C07, step 2: the weighted encoder followed by a weighted solver, as one solver for tools/fuzz.py.

    python3 -I tools/acdcw_solve.py --solver CMD [tools/acdcw.py options] INSTANCE

Writes the constraints into a temporary copy of INSTANCE (tools/acdcw.py), runs CMD on that copy, and prints the
solver's output with the v line cut to INSTANCE's variables: the auxiliary variables are dropped, and variables the
solver did not see (they occur in no clause) are set to 0. Exits with the solver's exit code. --keep FILE also
keeps the encoded copy.
"""

from __future__ import annotations

import argparse
import os
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import acdcw as A  # noqa: E402


def fix_v(line: str, n: int) -> str:
    """The v line restricted to variables 1 to n, as a 0/1 string or as literals, whichever the solver printed."""
    tokens = line.split()[1:]
    if len(tokens) == 1 and tokens[0] and set(tokens[0]) <= {"0", "1"}:
        bits = tokens[0][:n]
        return "v " + bits + "0" * (n - len(bits))
    lits = [int(t) for t in tokens if t != "0" and abs(int(t)) <= n]
    seen = {abs(x) for x in lits}
    lits += [-v for v in range(1, n + 1) if v not in seen]
    return "v " + " ".join(str(x) for x in sorted(lits, key=abs))


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0], allow_abbrev=False)
    ap.add_argument("--solver", required=True, help="the solver command; the encoded file is its last argument")
    ap.add_argument("--keep", help="also write the encoded file here")
    a, rest = ap.parse_known_args(argv)
    o = A.parser().parse_args(rest)
    inst = A.read_input(o.instance, o.format)
    text, _ = A.encode_text(inst, o)
    if a.keep:
        Path(a.keep).write_text(text)
    fd, path = tempfile.mkstemp(suffix=".wcnf")
    try:
        with os.fdopen(fd, "w") as f:
            f.write(text)
        proc = subprocess.run(shlex.split(a.solver) + [path], capture_output=True, text=True)
    finally:
        os.unlink(path)
    out = [fix_v(line, inst.num_vars) if line.startswith("v ") else line for line in proc.stdout.splitlines()]
    sys.stdout.write("\n".join(out) + "\n")
    sys.stderr.write(proc.stderr)
    return proc.returncode


if __name__ == "__main__":
    sys.exit(main())
