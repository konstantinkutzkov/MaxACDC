#!/usr/bin/env python3
"""C07, step 4, the hour runs (21 Nov): WMaxCDCL 2026 with and without MaxACDC's constraints on the hard Ising
instances, an hour of CPU each.

    python3 -I tools/analysis/c07_hour.py list
    python3 -I tools/analysis/c07_hour.py run [--jobs 6] [--max-load 4]
    python3 -I tools/analysis/c07_hour.py report

The user, 21 Nov: "Yes, start the hour runs overnight", on the proposal after the 5-minute screen
(tools/analysis/c07_screen.py, notes/results.md): the 18 chains of 100 to 200 spins and the six 3D tori of 216 and
343 spins, both configurations, 48 runs. Everything else is the screen's: the same two files per instance, the same
frozen binary (16ed8138176d, checked), seed 1, the output through a pseudo-terminal, the optimum check against the
Biq Mac library, 6 runs at a time; only the limit is 3,600 s of CPU. Rows go to results/c07_hour.csv, outputs to
results/raw/c07_hour/out/<config>/ (not committed); runs already in the file are not repeated, so the same command
resumes a stopped batch.
"""
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import c07_screen as S  # noqa: E402

HOUR = [f"ising{p}-{n}_{s}" for p in ("2.5", "3.0") for n in (100, 150, 200) for s in (5555, 6666, 7777)] + \
       [f"t3g{k}_{s}" for k in (6, 7) for s in (5555, 6666, 7777)]

if __name__ == "__main__":
    S.configure("c07_hour", 3600, HOUR)
    assert len(S.instances()) == 24
    sys.exit(S.main(sys.argv))
