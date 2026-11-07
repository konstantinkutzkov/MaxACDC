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
- The switches of MaxACDC are named `-acdc-<something>` (decided 7 Nov). The first two were named `-c04-count` and `-c04-fixed` until then.
- The switch `-acdc-count` (C04, step 1). At each bound conflict, it counts the refuted literal ℓ and the constraint C(ℓ) it would give, evaluated right after the backjump, and prints one line `c acdc-count {...}` at the end, also at SIGTERM (`c c04 {...}` until 7 Nov). The search is unchanged: with and without the switch, the improving solutions and the conflict counts are identical. The code is marked "MaxACDC" in `core/Solver.h`, `core/Solver.cc` (the end of the file, and two places in `search()` and `addHardClausesForSoftClauses()`) and `simp/Main.cc`.
- The switch `-acdc-fixed` (C04, step 2, first version): the pruning constraints of the fixed orientation (`../PLAN.md`, part 2).
  - Each variable that occurs in no hard clause and in no soft clause of more than two literals gets one constraint C(ℓ_v). ℓ_v is the paper's preferred literal, by the sign of the effective gap. Equal terms are merged into weights, and complementary terms cancel.
  - Only the main search's propagation (`lPropagate`) checks the constraints: a constraint is checked when ℓ_v becomes false and when one of its terms becomes true. A check recounts the true terms, because other routines assign and undo literals on the trail without `cancelUntil`. It forces the open terms whose weight exceeds the slack, or returns a conflict clause.
  - A variable already assigned at level 0 when the constraints are built gets no constraint either: MaxCDCL may have removed, as satisfied, a hard clause that blocks its flip. The exactness harness found this case (7 Nov): with x₅ = 0 forced by two hard clauses that were already removed, C(x₅) excluded the optimum.
  - The clauses are reduced by the level-0 literals before the constraints are built: a satisfied clause drops out, false and repeated literals are removed, and a tautology drops out. MaxCDCL keeps some clauses only partly reduced at that point, so without this the gaps and terms depended on the order in which it read the clauses (found by the recomputation of C04, step 3, on 7 Nov).
  - Reason and conflict clauses are created at once, as MaxCDCL's cardinality reasoning does, and kept as learned clauses of the local tier.
  - One change outside the constraints, also only with the switch: when a new solution in `search()` leaves UB = 1, the free soft literals are hardened at level 0, as `solve_()` does before a try with UB = 1, because `lookahead_()` asserts that they are all assigned then. On 500 random Max 2-SAT instances, MaxCDCL without the switch never took this path; with the switch, one instance did and stopped at that assertion (7 Nov).
  - At the end and at SIGTERM, it prints one line `c acdc-fixed {...}`.
  - The code is marked "MaxACDC" in `core/Solver.h`, `core/Solver.cc` (the end of the file, `propagate()`, `lPropagate()`, `search()` and `addHardClausesForSoftClauses()`) and `simp/Main.cc`.
- The switch `-acdc-dump` (C04, step 3), used with `-acdc-fixed`. At the start, it prints the literals fixed at level 0, the variables MaxCDCL has already eliminated or substituted, and for every variable its constraint or why it has none, as `c acdc-dump ...` lines. `tools/analysis/c04_recompute.py` recomputes them from the instance.
- `o` lines are flushed when they are printed, in every configuration (`search()`, the SCIP branch of `solve_()`, and `simp/Main.cc` for a given initial bound; marked "MaxACDC"). MaxCDCL does not catch SIGTERM, so a run killed at the timeout lost the `o` lines still in its output buffer, and the runner recorded a stale best cost (7 Nov). The search is unchanged.
- SIGTERM is caught in every configuration (C04, step 4; `simp/Main.cc`, marked "MaxACDC"). At the end of a run, MaxCDCL prints its summary statistics (restarts, conflicts, decisions, propagations, CPU time); a run killed at the timeout lost them, except with `-acdc-count` or `-acdc-fixed`, which already caught SIGTERM. Now every run prints them at SIGTERM, as at SIGINT, and the handler flushes the output before `_exit()`. The search is unchanged: on 7 instances, in both configurations, the `o` lines, the solution and the conflict and decision counts are identical before and after (7 Nov).

## Build

On macOS, without SCIP: `make -C code/simp` gives `code/simp/maxacdc`. After changing a header, run `make -C code/simp clean` first: the Makefile does not rebuild every object file that includes the header, and objects built against an older class layout make the binary crash. Without options, this binary is the configuration MaxCDCL2026 of the evaluation. It handles unweighted instances only: on a weighted file in the 2022 format, it stops at the assertion `weight == 1`.

## Exactness

Every change must pass the exactness harness against brute force, run in `solver/`:

```bash
python3 tools/fuzz.py --solver maxacdc/code/simp/maxacdc --configs tools/fuzz_configs_maxacdc.txt --unweighted --exit-codes 20,30 --save-dir tests/regressions_maxacdc --count 1000
```

```bash
python3 tools/fuzz.py --solver maxacdc/code/simp/maxacdc --configs tools/fuzz_configs_maxacdc.txt --unweighted --max2sat --exit-codes 20,30 --save-dir tests/regressions_maxacdc --count 1000
```

The second run draws Max 2-SAT: soft clauses of one or two literals and no hard clauses. Only there do the constraints of `-acdc-fixed` act often: on about half of its instances, against 1 in 300 on the default draw, whose hard clauses and longer clauses leave few variables a constraint (7 Nov).

The unchanged fork passed 1,000 random instances (seed 1) on 2026-11-05.
