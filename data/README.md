# Datasets and Benchmarks

This directory holds download scripts and metadata helpers for the benchmarks used in:

> **Accumulating Local Pruning Constraints for Exact Max-SAT**  
> Konstantin Kutzkov (2026)

Large benchmark archives are excluded by `.gitignore` (the MaxSAT Evaluation collection alone is ~55 GiB). Only scripts, small manifests, and extracted statistics are tracked in git.

---

## 1. Industrial Benchmarks: MaxSAT Evaluation 2026 (Section 5 & Appendix B)

All industrial solver experiments (`MaxACDC` vs. `MaxCDCL` and `WMaxACDC` vs. `WMaxCDCL`) use the complete Exact benchmark suites from the **MaxSAT Evaluation: Complete Benchmark Collection (2026)** archived on Zenodo ([doi:10.5281/zenodo.21283148](https://doi.org/10.5281/zenodo.21283148), CC BY 4.0; Jabs et al., 2026), together with the official evaluation metadata and results ([doi:10.5281/zenodo.21358014](https://doi.org/10.5281/zenodo.21358014)):

| Track | Instances | Families | Qualified ($S/V \ge 1\%$) | Manifest & Raw 3,600 s Results |
|---|---:|---:|---:|---|
| Exact Unweighted (`2026-exact-unweighted`) | 607 | 65 | 450 | `solver/results/mse2026_unweighted_manifest.csv`, `solver/results/mse2026_unweighted_3600s.csv` |
| Exact Weighted (`2026-exact-weighted`) | 609 | 45 | 351 | `solver/results/mse2026_weighted_manifest.csv`, `solver/results/mse2026_weighted_3600s_dual.csv` (and eager ablation `mse2026_weighted_3600s_v3.csv`) |

### Format

Instances are stored in the post-2022 normalized **WCNF** format (compressed as `<hash>.wcnf.xz` inside per-submission-year `.zip` archives):
- Hard clauses are lines `h l1 ... lk 0`.
- Soft clauses are lines `w l1 ... lk 0` with positive integer weight `w`.

### Downloading the Collection

1. Download the two SQLite metadata databases (`meta.db` and `base.db`, ~52 MB total) from [Zenodo record 21283148](https://zenodo.org/records/21283148) into `data/mse/metadata/`.
2. Run the collection download script to fetch and MD5-verify the submission-year archives (`2013.zip`–`2024.zip`, `2026.zip`, and `unknown.zip`; ~54.8 GiB total) into `data/mse/collection/`:
   ```bash
   sh data/fetch_collection.sh
   ```
3. The experiment runner (`solver/tools/run_mse2026.py`) decompresses `.wcnf.xz` files directly from `data/mse/collection/*.zip` using `data/mse/metadata/{meta,base}.db`, so the `.zip` archives do not need to be unpacked.

---

## 2. Synthetic Structured Formulas (Section 3 & Appendix A)

The controlled valid-assignment enumeration (Experiment A, 501 instances) and reference DPLL search-tree experiments (Experiment B) require **no external data download**. All instances are generated deterministically with fixed random seeds by `solver/tools/analysis/sec3_pruning_behavior.py` (with complete raw outputs saved in `solver/results/sec3_pruning_behavior.json`):

1. **Random $d$-regular Max-Cut:** Simple $d$-regular graphs sampled via the configuration model ($d \in \{3, \dots, 8\}$ at $n = 18$ for Experiment A; $d \in \{3, 4, 6, 8, 10\}$ at $n = 24$ for Experiment B).
2. **2D toroidal $\pm 1$ Ising spin glasses:** Even-sided bipartite tori ($4{\times}4$, $4{\times}6$, and $6{\times}6$) with uniform random $\pm 1$ edge signs, plus the unfrustrated $4{\times}4$ unweighted Max-Cut baseline.
3. **Erdős–Rényi $G(n, p)$ Max-Cut density sweep:** Unweighted Max-Cut across sparse-to-dense edge probabilities ($n = 18$ for Experiment A; $n = 22$ for Experiment B).
4. **Random Max $k$-SAT ($k \in \{2, 3\}$):** Random clauses at ratios $m/n \in \{2, 4, 6\}$ under unit weights ($w = 1$) and geometric weights ($w \in \{1, 2, 4, 8, 16\}$), at $n = 18$ (Experiment A) and $n = 22$ (Experiment B).

In the Max-Cut to Max 2-SAT encoding, an antiferromagnetic ($+1$) edge $\{u, v\}$ yields clauses $(u \vee v)$ and $(\neg u \vee \neg v)$, while a ferromagnetic ($-1$) edge yields $(u \vee \neg v)$ and $(\neg u \vee v)$.

---

## 3. Auxiliary Development Scripts in This Directory

The remaining tracked files in `data/` were used during earlier solver development, exactness testing, and dataset exploration, and are **not** required to reproduce the paper's results:

- `fetch.sh`, `prepare.sh`, `manifest.py`, `optima_biqmac.csv`, `sets.csv`: Fetch, convert, and index smaller public benchmark sets (Biq Mac Max-Cut/Ising, Borchers–Furman random Max-SAT, and small MaxSAT Lib subsets) used for early prototyping and regression testing.
- `mse_shares.py`: Computes summary statistics over `data/mse/metadata/{meta,base}.db` (hard/soft clause shares, unit-soft ratios, and soft-variable density across MaxSAT Evaluation tracks).
