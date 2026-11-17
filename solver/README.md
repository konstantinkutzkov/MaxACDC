# solver

The code of the MaxACDC project: the solver, its tests and its experiments. The work plan and its tickets are in `PLAN.md`; the design notes, the results and the review reports are in `notes/`.

## Layout

- `maxacdc/`: the solver, MaxACDC, a fork of MaxCDCL 2026 with pruning constraints. `maxacdc/README.md` says how to build, run and test it; `maxacdc/FORK.md` describes every change against MaxCDCL.
- `tools/`: Python generators, the brute-force checker, the exactness harness (`fuzz.py`), the experiment runners and the analysis scripts (`tools/README.md`).
- `tests/`: the regressions and the known failures of the exactness harness (`regressions_maxacdc/`), reproducers of a defect of MaxCDCL itself (`upstream_maxcdcl/`, ticket C22), and small example instances (`data/`).
- `results/`: CSV summaries of the experiments; their raw outputs, in `results/raw/`, are not committed.
- `external/`: the external solvers of the baselines (T20), built locally.
- `notes/`: design notes, results and review reports.

AccuSolver, the DPLL prototype of part 1 of the plan (2 to 5 Nov), was retired on 17 Nov (C21). Its sources, its C++ tests and its CMake build are at the git tag `accusolver-last`.
