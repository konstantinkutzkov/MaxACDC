# tools

The Python tooling for the solver. It needs Python 3.11 or newer (for `tomllib`) and otherwise only the standard library; the scripts in `analysis/` also need SciPy.

- `wcnf.py` reads WCNF (both formats), CNF and Max-Cut edge lists. It is independent of the C++ reader, so the tools can cross-check the solver. It also writes WCNF and evaluates assignments.
- `gen.py` generates instances from a seed:
  - random weighted partial Max-k-SAT, optionally with satisfiable (planted) hard clauses;
  - the paper's random models;
  - Max 2-SAT with random signs on G(n, p);
  - Max-Cut edge lists on G(n, p), random regular graphs and block models.
- `brute.py` computes the exact optimum by enumerating all assignments, with a bit-sliced count (up to about 22 variables).
- `check.py` checks a solver's output: the format, the hard clauses, and that the `o` line matches the `v` line. With `--brute`, it also checks against the exact optimum.
- `fuzz.py` is the exactness harness, the gate of every ticket.
  - It runs the solver, by default the MaxACDC fork (`maxacdc/code/simp/maxacdc`), on random small instances under every configuration in `fuzz_configs_maxacdc.txt`, and compares the results with brute force. The fork handles unweighted instances only and exits with the evaluation's codes, so its gate adds `--unweighted --exit-codes 20,30`, and `--max2sat` for the Max 2-SAT draw.
  - It shrinks each failing instance and saves it to `tests/regressions_maxacdc/`. Later runs replay the saved files first, and run the known failures listed in `known_failures.txt` there, which must still fail.
  - A ticket that adds a switch adds its combinations to `fuzz_configs_maxacdc.txt`.
  - The no-switch fuzz case exercises default low-degree preprocessing. The plain baseline uses `-no-acdc-low-degree` on current forks. Encoder-only reference checks use the same opt-out to exercise the original input and compare clauses against frozen binaries.
  - The gate of the WMaxACDC fork (C41) draws weighted formulas, so it runs without `--unweighted`: `python3 tools/fuzz.py --solver wmaxacdc/code/simp/wmaxacdc --configs tools/fuzz_configs_wmaxacdc.txt --exit-codes 20,30 --save-dir tests/regressions_wmaxacdc --count 1000`, with `--max2sat` for the weighted Max 2-SAT draw, seeds 1 and 2. Its identity check against WMaxCDCL 2026 is `tools/analysis/c41_identity.py`, and its encoder's checks against `acdcw.py`, MaxACDC and brute force are `tools/analysis/c41_encoder_check.py`.
  - `tests/fake_solver.py` stands in for a solver in the harness's own tests, and can inject faults.
- **Builds and memory (22 Nov, C45 and C46).** The gate runs the debug build (`make` in `maxacdc/code/simp` and `wmaxacdc/code/simp`: `-D DEBUG`, asserts on). Timed runs use the release build (`make r`: `maxacdc_release`, `wmaxacdc_release`, `-D NDEBUG`), frozen by checksum; C45 checked that both builds give the same search (`tools/analysis/c45_release_check.py`). Every run report gives the peak memory (the `rss` column of `c19_dev.run_one`, from `/usr/bin/time -l`) of both configurations and their ratio, and every solver change checks memory as well as time (the user: "we should always check the memory usage from now"; `tools/analysis/c46_check.py`).
- `acdcw.py` (C07, step 2) writes MaxACDC's constraints with weights into a weighted formula, as hard clauses after the formula's own, for any solver of weighted formulas (`notes/c07_design.md`, route A). It reads WCNF or, with `--format maxcut`, a Max-Cut edge list; `--none` writes the formula alone. Its defaults are MaxACDC's default selection. Since C43 (21 Nov) it orients each variable by all its soft clauses, as both forks; `--orient-short` gives the rule until then (unit and binary soft clauses only), as the forks' `-acdc-orient-short`.
  - `acdcw_solve.py --solver CMD` runs the encoder and then CMD on the encoded copy, and cuts the auxiliary variables from the `v` line, so that `fuzz.py` can test the pair against brute force: `python3 tools/fuzz.py --solver "python3 -I tools/acdcw_solve.py --solver 'external/wmaxcdcl-2026/src/WMaxCDCL2026/bin/wmaxcdcl -verb=0'" --configs tools/fuzz_configs_acdcw.txt --exit-codes 20,30 --save-dir tests/regressions_acdcw` (`fuzz.py` itself runs without `-I`, which would hide its sibling modules).
  - Tests without a solver: `tools/tests/test_acdcw.py`. With unit weights against MaxACDC's own constraints: `tools/analysis/c07_compare.py`.
- `diff_fuzz.py` is the differential test for instances too large for brute force. It draws random instances as `fuzz.py` does, with up to `--max-vars` variables, and checks that every configuration of a file finds the optimum of a reference configuration (default: the solver without switches). It found two defects of C13 step 2 that the exactness harness found only later.
- `run.py` is the experiment runner (T16).
  - A grid file in `grids/` names the configurations (AccuSolver switches), the instance sets (glob patterns, with extra switches such as `--format=maxcut`), the local-search seeds, the timeout and, optionally, a CSV of known optima.
  - AccuSolver was retired in C21 (17 Nov; git tag `accusolver-last`): a grid's `[configs]` need its binary. The fork runs as an `[external.NAME]` entry, as in `grids/c01_fork.toml`.
  - Each run's `c stats` line becomes one row of `results/NAME.csv`, with the set, the configuration, the seed, the status (TIMEOUT for runs it killed), the wall time, the CPU and the OS. The raw output goes to `results/raw/NAME/`, which git ignores.
  - It checks that all runs agree on each instance's cost and match the known optima, and prints a summary per set and configuration: solved runs, timeouts, PAR-2, and nodes and time on the instances that every configuration solved.
  - It refuses a solver that is not a Release build unless `--any-build` is given. `--jobs` runs in parallel, which makes the times noisier.
  - External solvers (T20) are given as command lines in `[external.NAME]` tables, with separate lines for weighted and unweighted instances where needed.
    - Instances in other formats are converted once to the 2022 WCNF format, in `data/converted/`.
    - At the timeout, the runner sends SIGTERM, so that the solver can print its best solution.
    - The status comes from the `s` line and the cost from the last `o` line.
    - `tests/fake_external.py` stands in for such a solver in the tests.
- `analysis/` holds the scripts behind the tables and statistics in `notes/results.md`, named after their ticket. They read the runner's CSV files and print Markdown. For T18:
  - `t18_tables.py`: the tables of both stages, and how often C(v) acts;
  - `t18_significance.py`: the paired tests of failed against failed-full, and the instances that only one of them solved;
  - `t18_checks.py`: the cost and repeatability checks;
  - `t18_degree.py`: the plain and the effective degree of the instances against the gain from C(v);
  - `t18_profile.py`, `t18_profile_parts.py` and `t18_counters.py`: the profiles of failed, failed-cv and failed-full on four instances, their split into the parts of the search, and the instructions, cycles and memory (macOS: `/usr/bin/sample` and `/usr/bin/time -l`).
- For C01, `c01_compare.py` compares the unchanged MaxACDC fork (`../maxacdc/`) with MaxCDCL in the finished T20 runs.
- For C03, `c03_lemma_toys.py` checks Lemma 2.4′ in MaxCDCL's extended formula by brute force on toy instances (design notes, Section 1).
- For C04, `c04_count.py` sums the counts of the fork's `-acdc-count` switch per set (step 1 of C04). `c04_recompute.py` (step 3) recomputes the constraints of `-acdc-fixed` from the instance and compares them with the fork's `-acdc-dump`. On instances with hard clauses and at most 20 variables, it also tests exactly that no variable with a constraint can break a hard clause by a flip. `c04_compare.py` (step 4) compares the fork without and with `-acdc-fixed` from the runner's CSV files and raw outputs (grid `grids/c04_compare.toml`).
- For C10, `c10_seeds.py` (step 1) measures how much the fork's conflicts and time vary with the random seed (`-rnd-seed`), without and with `-acdc-fixed`, and whether the difference between the two is larger than that spread (grid `grids/c10_seeds.toml`).
- For C11, `c11_profile.py` profiles the fork with macOS `sample` (`run`), splits the time per conflict into the parts of the search (`parts`), and lists the lookahead's source lines whose time grows with the constraints (`lines`).
- For C12, `c12_reasons.py` compares the reason clauses kept (`-acdc-keep-reasons`) and only for the analysis, and the plain fork, over 10 seeds: conflicts, time, time per conflict and the lookahead's calls and cuts (grid `grids/c12_reasons.toml`). `c12_directions.py` (step 2) adds the check's missing direction. It compares the new reasons and the kept clauses with both directions against the one-way runs of `c12_reasons`, on conflicts and the counters that explain them (grid `grids/c12_directions.toml`).
- For C13 step 7, `c13_trace.py` reads the trace that the fork writes with `-acdc-trace=<file>` (the lookahead's contradictions with their groups, the node's assignment and the clause database): `python3 tools/analysis/c13_trace.py TRACE [--stats SOLVER_OUTPUT]` prints a summary and checks it for consistency, against the trailer and the solver's counters. `c13_necessity.py` (step 7b) replays a trace and tests each contradiction: unit propagation on the database, the node's assignment and the explanations (it must reproduce the contradiction), and the classes needed logically / needed by propagation / not needed, with unit propagation and z3, against the database at the time (D) and at the start of the search (D0): `python3 tools/analysis/c13_necessity.py TRACE [--name NAME] [--csv results/c13_necessity.csv] [--limit N] [--no-sat]`. Tests: `tools/tests/test_c13_trace.py`, `tools/tests/test_c13_necessity.py`.
- For C13 step 6, `c13_grid.py` is the grid that asks what the constraints gain: `python3 tools/analysis/c13_grid.py run --seeds 30 --binary COPY` runs the panel under four configurations (plain, `-acdc-fixed`, `-acdc-fixed -acdc-lookahead`, and the families as clauses) with seeds 1-30, under `/usr/bin/time -l`, and writes the instructions retired, the conflicts and the counters that explain them to `results/c13_grid.csv` (resumable); `report` prints the tables with the ratios of the medians and their bootstrap intervals. Tests: `tools/tests/test_c13_grid.py`. The exactness harness `fuzz.py` now prints, per configuration with `-acdc-lookahead`, in how many random instances each counter of the mode was above 0.
- `c13_profile.py` profiles the fork with macOS `sample` with and without the counters in the lookahead (`run`), and splits the CPU time per conflict into the C13 mode's code, the constraints of the main search, MaxCDCL's lookahead, and the rest, by source line (`parts`); like `c11_profile.py`, whose helpers it uses.
- For C14, `c14_clauses.py` compares the constraints' families written as permanent clauses (`-acdc-clauses`, way (a)) with the plain fork and the configurations of C12, on conflicts and the counters that explain them (grid `grids/c14_clauses.toml`). `c14_families.py` (step 2) counts the families exactly, over all instances of `data/sets.csv`, from the fork's `-acdc-dump`: the clauses per instance and per constraint, the terms, and the constraints per literal (`results/c14_families.csv`; `--table` prints the tables).

Examples, run in `solver/`:

```sh
python3 tools/gen.py maxsat --vars 18 --clauses 70 --lengths 1,2,3 --max-weight 1 --hard 0.2 --planted --seed 1 -o /tmp/a.wcnf
python3 tools/brute.py /tmp/a.wcnf
maxacdc/code/simp/maxacdc /tmp/a.wcnf > /tmp/a.out; python3 tools/check.py /tmp/a.wcnf /tmp/a.out --brute
python3 tools/fuzz.py --unweighted --exit-codes 20,30 --count 1000   # the gate: every configuration of the fork
python3 tools/run.py tools/grids/c01_fork.toml --dry-run          # list the runs of a grid
python3 tools/analysis/t18_tables.py results/t18_stage1.csv results/t18_stage2.csv  # the T18 tables
python3 -m unittest discover -s tools/tests
```
