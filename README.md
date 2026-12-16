# MaxACDC

Source code, synthetic evaluation scripts, MaxSAT Evaluation 2026 benchmark harness, and raw per-instance experimental data for:

> **[Accumulating Local Pruning Constraints for Exact Max-SAT](https://arxiv.org/abs/2612.24367)**  
> Konstantin Kutzkov (2026), arXiv:2612.24367

`MaxACDC` (unweighted) and `WMaxACDC` (weighted) are exact Weighted Partial Max-SAT solvers built on top of standalone `MaxCDCL 2026` and `WMaxCDCL 2026`. They store comparison-driven local pruning constraints lazily outside the CNF clause database and use them in a unified dual role: greedy local improvement on feasible solutions and on-demand explanation clause learning during backtracking.

## Repository Layout

- `solver/maxacdc/`: `MaxACDC` C++ source code (fork of `MaxCDCL 2026`; see `FORK.md` and `code/LICENSE`).
- `solver/wmaxacdc/`: `WMaxACDC` C++ source code (fork of `WMaxCDCL 2026`; see `FORK.md` and `code/LICENSE`).
- `solver/tools/analysis/sec3_pruning_behavior.py`: Self-contained Python script reproducing Section 3 (Experiment A exact valid-assignment enumeration and Experiment B reference DPLL with pruning-constraint propagation).
- `solver/results/sec3_pruning_behavior.json`: Raw per-configuration results for Section 3 and Appendix A.
- `solver/tools/run_mse2026.py`: Benchmark runner and model verifier for MaxSAT Evaluation 2026 Exact tracks.
- `solver/results/mse2026_unweighted_3600s.csv`, `solver/results/mse2026_unweighted_manifest.csv`: Raw 3,600 s per-instance results and manifest for all 607 Exact Unweighted instances.
- `solver/results/mse2026_weighted_3600s_dual.csv`, `solver/results/mse2026_weighted_3600s_v3.csv`, `solver/results/mse2026_weighted_manifest.csv`: Raw 3,600 s per-instance results (Dual-Role `WMaxACDC`, eager ablation `v3`, and baseline `WMaxCDCL`) and manifest for all 609 Exact Weighted instances.
- `solver/tools/analysis/make_jair_plots.py`: Reproducible `pgfplots` figure generator for Appendix B.1 (`fig_scatter.pdf`, `fig_paired_sorted.pdf`).
- `solver/tools/fuzz.py`, `solver/tools/tests/`: Exactness fuzzing harness and unit tests.
- `LICENSE`: MIT License covering all newly developed code and experimental result data (upstream `MaxCDCL`/`WMaxCDCL` MIT notices are retained in `solver/*/code/LICENSE`).

## Building the Solvers

Release binaries (`-O3 -DNDEBUG`, standalone without SCIP):

```bash
make -C solver/maxacdc/code/simp r
make -C solver/wmaxacdc/code/simp r
```

This produces `solver/maxacdc/code/simp/maxacdc_release` and `solver/wmaxacdc/code/simp/wmaxacdc_release`.

## Running the Paper Configurations

Exact Unweighted (`MaxACDC` vs. baseline `MaxCDCL`):

```bash
# Baseline MaxCDCL 2026
solver/maxacdc/code/simp/maxacdc_release -no-acdc-low-degree <instance.wcnf>

# MaxACDC (Dual-Role Lazy Dominance, default MSE 2026 configuration)
solver/maxacdc/code/simp/maxacdc_release \
  -no-acdc-low-degree -acdc-encode -acdc-lazy -acdc-max-delay=5 \
  -acdc-gate-hard-only -acdc-nonstrict -acdc-lk-cache -acdc-min-soft-pct=1 \
  <instance.wcnf>
```

Exact Weighted (`WMaxACDC` vs. baseline `WMaxCDCL`):

```bash
# Baseline WMaxCDCL 2026
solver/wmaxacdc/code/simp/wmaxacdc_release -no-acdc-low-degree <instance.wcnf>

# WMaxACDC (Dual-Role Lazy Dominance, default MSE 2026 configuration)
solver/wmaxacdc/code/simp/wmaxacdc_release \
  -no-acdc-low-degree -acdc-lazy -acdc-max-delay=5 \
  -acdc-gate-hard-only -acdc-nonstrict -acdc-lk-cache -acdc-min-soft-pct=1 \
  <instance.wcnf>
```

## Reproducing Synthetic Experiments and Plots

```bash
# Section 3 synthetic experiments (Experiments A and B, fixed random seeds)
python3 solver/tools/analysis/sec3_pruning_behavior.py

# Appendix B.1 vector PDF plots (requires TeX Live with pgfplots + libertine)
python3 solver/tools/analysis/make_jair_plots.py --out figures --compile

# Tool unit tests
python3 -m unittest discover -s solver/tools/tests
```
