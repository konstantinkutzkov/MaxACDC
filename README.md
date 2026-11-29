# MaxACDC

Research code for the practical phase of the Max 2-SAT project. MaxACDC is a fork of the MaxSAT solver MaxCDCL 2026 that adds pruning constraints; the repository also holds its exactness harness, the experiments and the notes. The theory paper and its Lean formalization are in the public repository [max-2-sat-arxiv](https://github.com/konstantinkutzkov/max-2-sat-arxiv).

This repository is private. It was split off on 12 November 2026 from the local branch `solver` of the paper repository, and its history keeps only `solver/` and `data/`.

The native solvers use low-degree elimination by default. The ordinary MaxACDC configuration adds its comparison constraints during preprocessing with `-acdc-encode`. [Preprocessing order and command lines](solver/maxacdc/README.md#run)

The [unweighted portfolio](solver/tools/portfolio.py) routes all-soft inputs directly to default MaxACDC. On a mixed input it collects and observes constraints while running native MaxCDCL, then can activate them after finding an incumbent. [CLI and default policy](solver/maxacdc/README.md#choosing-the-solver-path) · [Paired experiments](solver/notes/solver_selection.md)

## Layout

- `solver/PLAN.md`: the tickets (part 2, MaxACDC: C01 to C22; part 1, AccuSolver: the DPLL prototype, retired) and the conventions.
- `solver/maxacdc/`: the fork. `FORK.md` lists its switches and changes and how to build it; `code/LICENSE` is MaxCDCL's license.
- `solver/notes/`: the design notes (`practical_design_notes.md`), the results (`results.md`) and the handoff from the theory phase.
- `solver/tools/`: the exactness harness (`fuzz.py`), the experiment runner (`run.py`), the analysis scripts (`analysis/`) and the tests of the tools (`tests/`).
- `solver/results/`: the results as CSV files, among them MaxCDCL's numbers, run once per instance and seed (`maxcdcl_baseline.csv`). Raw solver output goes to `solver/results/raw/`, which is not committed.
- `solver/tests/`: the instances that the exactness harness saved.
- AccuSolver (part 1), retired on 17 Nov (C21): at the git tag `accusolver-last` (`solver/src/` and `solver/CMakeLists.txt` there).
- `solver/external/`: the baseline solvers; only its README is committed.
- `data/`: the instance sets. `README.md` describes them; `fetch.sh` and `prepare.sh` download and convert them into subfolders that are not committed.
- `scripts/verify_dense_max2sat_random_models.py`: the paper's random models, copied from the paper repository (commit `eb5a5e4`) because `solver/tools/gen.py` imports it. The other `scripts/` that the notes name are in the paper repository.

## Build and check

```bash
make -C solver/maxacdc/code/simp
```

```bash
python3 -m unittest discover -s solver/tools/tests
```
