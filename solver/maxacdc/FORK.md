# MaxACDC: the fork of MaxCDCL 2026

MaxACDC (Max-SAT with Accumulating Comparison-Driven Constraints) adds the pruning constraints to MaxCDCL 2026; the plan is part 2 of `../PLAN.md`. This folder starts as an unchanged copy of the unweighted MaxCDCL 2026. `README.md` and `code/LICENSE` are the originals: MIT, © 2022 Jordi Coll, Shuolin Li and Chu Min Li.

## Origin

`solver-MaxCDCL2026.zip` of the MaxSAT Evaluation 2026, Zenodo record [21358014](https://doi.org/10.5281/zenodo.21358014), downloaded on 2026-11-05. Its checksums are in `../external/README.md`, and the archive itself is in `../external/maxcdcl-2026/`.

- Copied: `README.md`, `.clang-format`, `.gitignore`, and `code/` without `code/deps/`.
- Left out, and still in `../external/maxcdcl-2026/`:
  - `bin/`: Linux binaries and the evaluation's run scripts;
  - `code/deps/`: the SCIP 9.2.4 tarball, 17.6 MB;
  - `debug/`: test instances;
  - `doc/`: the solver description, `MaxCDCL2026.pdf`;
  - `tools/`: build scripts that expect the original layout and a clean git tree;
  - `.vscode/`.

## Changes against MaxCDCL 2026

- `code/simp/Makefile`: the binary is `maxacdc` instead of `maxcdcl`.
- File permissions: the archive marks every file as executable; here they are 644.
- The switch `-c04-count` (C04, step 1). At each bound conflict, it counts the refuted literal p and the constraint C(p) it would give, evaluated right after the backjump, and prints one line `c c04 {...}` at the end, also at SIGTERM. The search is unchanged: with and without the switch, the improving solutions and the conflict counts are identical. The code is marked "MaxACDC" in `core/Solver.h`, `core/Solver.cc` (the end of the file, and two places in `search()` and `addHardClausesForSoftClauses()`) and `simp/Main.cc`.

## Build

On macOS, without SCIP: `make -C code/simp` gives `code/simp/maxacdc`. After changing a header, run `make -C code/simp clean` first: the Makefile does not rebuild every object file that includes the header, and objects built against an older class layout make the binary crash. Without options, this binary is the configuration MaxCDCL2026 of the evaluation. It handles unweighted instances only: on a weighted file in the 2022 format, it stops at the assertion `weight == 1`.

## Exactness

Every change must pass the exactness harness against brute force, run in `solver/`:

```bash
python3 tools/fuzz.py --solver maxacdc/code/simp/maxacdc --configs tools/fuzz_configs_maxacdc.txt --unweighted --exit-codes 20,30 --save-dir tests/regressions_maxacdc --count 1000
```

The unchanged fork passed 1,000 random instances (seed 1) on 2026-11-05.
