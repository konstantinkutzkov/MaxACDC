# Weighted Lazy ACDC (`wmaxacdc`) — Engineering Plan & Experiment Log

This document is the single source of truth for what is **done**, what **needs to be done**, and the recorded benchmark verdicts for lazy ACDC constraint evaluation in `solver/wmaxacdc/` (and any follow-on backport to unweighted `solver/maxacdc/`).

---

## Current Status (at commit `e09b9f6`)

- **Default `-acdc-lazy` behavior (`H3a_pre`):** `pre_lk=on`, `lk=on` (probe-gated via `lazyLkTouched`), `pre_prop=on`, `lk_prop=off`, `bin=off`, `promote=0`.
- **Current 60-instance × 300 s baseline (25 weighted families, 0 mismatches across 300 runs):**

| Config | Solved | PAR-2 | Plain-41 sum | All-39 sum | Total Instr | Max RSS |
|---|---:|---:|---:|---:|---:|---:|
| `plain` (WMaxCDCL 2026) | 41 / 60 | 243.02 s | 3181.1 s | 2826.3 s | 85.58 T | 1715.1 MB |
| `eager` (`-acdc-encode`) | 45 / 60 | 192.05 s | 2316.6 s | 1716.6 s | 57.37 T | 2378.7 MB |
| **`-acdc-lazy` default (`H3a_pre`)** | **47 / 60** | **177.75 s** | **2268.8 s** | 1871.3 s | **57.13 T** | **1098.9 MB** |
| *Oracle VBS (union of 5 tested configs)* | *48 / 60* | *163.05 s* | — | — | — | — |

---

## Master Checklist — Done vs. To Do

### Done (`WMaxACDC` — committed in `e09b9f6`)
- [x] **Step 1 — Native 64-bit / 128-bit lazy evaluator (`AcdcLazy.cc`):** Flat CSR storage, 0 upfront clauses / aux vars, no 12-term truncation, 3-tier watched conflict check, `cancelUntilBeginning()` recovery sync, optional level-0 promotion, debug `lazyVerifyNoneViolated()`.
- [x] **H0 — Hot-path cleanup (always on):** Removed `cpuTime()` (`getrusage`) from `lazyCheck()`; $O(1)$ skip for non-watched variables (`var > lazyMaxWatchedVar`).
- [x] **H2 — Pre-lookahead lazy check (`-acdc-lazy-pre-lk`, default ON):** Checks lazy constraints before `lookaheadQscore()` so BCP-violated nodes skip wasted lookahead.
- [x] **Phase 1 / H1a — Probe-gated lookahead core & unit extraction (`-acdc-lazy-lk`, default ON):** 1-bit `lazyLkTouched` probe guard cuts lookahead `lazyCheck` calls by 22×–880× while letting lazy constraints extract lookahead cores (`lk_cores`) and units (`lk_units`).
- [x] **Phase 1 / H1b — Lookahead lazy unit propagation (`-acdc-lazy-lk-prop`, default OFF):** Implemented and verified; kept behind opt-in toggle (slightly slower overall than `H1a`).
- [x] **Phase 2 / H3a — Pre-search lazy unit propagation (`-acdc-lazy-pre-prop`, default ON):** Zero-clause lazy propagation inside `findAMOs()` and `failedLiteralDetection()`; also fixed `trimSoftLiterals(true)` edge case (`wlazy-h3a-trim-pborder.wcnf`).
- [x] **Phase 2 / H3b — Pre-search 0-aux binary implicates (`-acdc-lazy-bin`, default OFF):** Implemented and verified; kept behind opt-in toggle (localized wins on `quantum`/`t2g20_6666`, net worse overall at 300 s).
- [x] **60-instance × 300 s validation & default promotion:** Confirmed `H3a_pre` dominates `plain`, `eager`, `H1a_K0`, and `H3b_bin` with 0 solved-count regressions against any ACDC variant and 2.16× lower peak RSS than `eager`; made `H3a_pre` the default of `-acdc-lazy` and pushed (`e09b9f6`).

### To Do — Ordered Roadmap

#### Phase 3 — Weighted Lazy Search & Pre-Init Quality (`WMaxACDC`) — **COMPLETED (ALL DROPPED)**
All three Phase 3 hypotheses were empirically tested/probed on top of the `e09b9f6` default (`H3a_pre`) and dropped:
- [x] **H5 — Level-aware weighted conflict cover synthesis (`DROPPED`):**
  - *Tested:* Min-MaxLevel + heaviest-first selection within `0 < lv <= minTermLv` (and keeping `lv <= decisionLevel()` first in lookahead).
  - *Result (4 high-conflict instances, 0 mismatches):* Identical on `netc-aad287b4` (8.45→8.42 s) and `irbc-c6ad0c56` (8.33→8.33 s), but **+37.7% slower** on `maxcut-c82d31b6` (33.23→45.76 s, +34% instr) and **+102.0% slower** on `t2g20_5555` (34.33→69.36 s, +100% instr, conflicts 12.6k→20.6k).
  - *Why:* Replacing strictly lower-level terms with heavier higher-level terms (`lv == minTermLv` or near `decisionLevel()`) puts more literals at the top decision level, hurting 1-UIP resolution and backjump depth. The baseline rule (**lowest decision level first, tie-break heaviest first**) is clearly better. **Verdict: DROP (reverted cleanly).**
- [x] **H4 — Recovery persistence & lean (compact/binary-only) promotion (`DROPPED`):**
  - *Probed:* `-acdc-lazy-promote=2` at tight caps (`cap=4`, `cap=16`) on top of `H3a_pre` across 5 instances (`t2g20_5555`, `mpe-30-6-n2`, `maxcut-c82d31b6`, `qc-25d5f3c8`, `netc-aad287b4`).
  - *Result:* Even at `cap=4`, mid-search promotion regressed on `t2g20_5555` (34.63→36.84 s), `netc-aad287b4` (8.43→12.03 s, +43%), and severely on `qc-25d5f3c8` (57.25→92.74 s, +62% from promoting just 2 clauses), while only saving ~1.8 s on `mpe-30-6-n2` (20.12→18.28 s). **Verdict: DROP (keep `-acdc-lazy-promote=0` default).**
- [x] **H6 — Fast, capped 2-literal escape probing in `encInit` (`DROPPED`):**
  - *Probed:* Measured `eager`'s escape-probing yield (`esc_units`, `esc_refuted`, `time`) across 14 diverse weighted instances from the 60-instance suite.
  - *Result:* **12 / 14 instances yielded `0` escape units and `0` refuted escapes** (while spending up to 1.34 s probing); the only non-zero cases were `miplib-1cdd` (429 `esc_units`, already solved in ~7 s) and `staff-b84a` (36 `esc_units`, where lazy already solves in 255 s while `eager` times out). **Verdict: DROP.**

#### Phase 4 — Solver-Level Bottlenecks & Final Weighted Validation (`WMaxACDC`, COMPLETED)
- [x] **WMaxCDCL lookahead heap cache + deterministic total order (`-acdc-lk-order`, `-acdc-lk-cache`):**
  - *Root cause:* Cross-family stack profiling showed `orderHeapLookahead` (`pickLookaheadVar()` + `Heap::insert()`) consumed **81.5%** of CPU on `ising2.5-100`, **32.3%** on `maxcut-bca71b50`, **29.2%** on `t2g20_5555`, and **21.5%** on `mpe-40-5-n10` (popping and re-inserting the same ~600 soft vars across ~1,000 cores per `moreLookahead()` call).
  - *Changes:* (1) Added sorted prefix cache (`lkPrefixVar`/`lkPrefixW`/`lkPrefixAct` + $O(1)$ slot invalidation `lkPrefixPos` + exact 2-way merge with `orderHeapLookahead`) inside `moreLookahead()`. (2) Fixed 5 upstream WMaxCDCL heap-invariant bugs under `acdcLkValidHeap` (`resetConflicts`, `resetConflicts_`, `eliminateEqLits_`, `updateCoreAfterAssignment`, `setLitWeightBeforeCancelAssignment`, plus `initialization()` heap build), verified by `#ifndef NDEBUG` full min-heap assertions. (3) Added strict total-order tie-breaking `(weight, activityLB, var_id)` on `orderHeapLookahead` and `(weight, var_id)` on `lastConflLits` behind `-acdc-lk-order` (implied by `-acdc-lk-cache`), eliminating all lookahead ties while preserving input variable-ID block locality (dropped hashed multi-seed tie-breaking after verifying it broke block locality on `ht-4bcbd886`/`asp-63c5572d` and single deterministic runs per instance are the exact MaxSAT standard).
  - *Controlled 60-instance × 300 s A/B (`-acdc-lk-order` vs. `-acdc-lk-cache` under `-acdc-lazy`, `scratch/wlazy_bench60_seeded.csv` `seed=0`, 0 mismatches across 480 runs):*
    - **46 / 46 solved instances matched bit-for-bit on BOTH conflicts and decisions** (100% search-identical!).
    - **Pure speedup on solved-46:** CPU time **2,596.1 s → 2,089.8 s** (**−506.3 s / −19.5%**, **1.24×**), instructions **27.68 T → 22.34 T (−19.3%)**, **0.0% worst-case instruction overhead** across all 46 instances. Top pure speedups: `ising3.0-100_5555` **2.44×** (`115.7 → 47.4 s`), `ising3.0-100_6666` **2.31×**, `ising2.5-100_6666` & `5555` **1.89×**, all 10 MPE networks **1.19×–1.28×**, `irbc` **1.24×**, `rail-38cc273f` **1.44×** conflict throughput.
    - **Overall 60-instance comparison:** `H3a_lkc` (`-acdc-lazy -acdc-lk-cache`) **46/60**, **PAR-2 174.83 s** (best overall vs. `H3a_pre` 47/60 177.75 s, `H3a_order` 46/60 183.27 s, `eager` 45/60 192.05 s, `plain` 41/60 243.02 s), **Plain-41 sum 1,969.6 s** (−299.2 s vs. `H3a_pre`, −38.1% vs. `plain`), **Total Instr 54.67 T** (lowest overall). Family PAR-2 vs. `H3a_pre`: **Ising 136.4 → 105.8 s**, **MPE 95.4 → 70.5 s** (beating `eager` 89.3 s!), **Max-Cut 61.7 → 50.9 s**, **Highschool 345.7 → 343.0 s**.
  - *Ablation findings:*
    - Hash-permuted variable tie-breaking (tested earlier as `seed=1`: 44/60, PAR-2 190.16 s) was 5.9% faster on the 44 commonly solved instances, but scattered cores across unrelated blocks on structured instances (`ht-4bcbd886` & `asp-63c5572d`, +18–21% longer learned soft conflict clauses), confirming identity `var_id` tie-breaking is strictly preferable.
    - A 9-way bitmask ablation on `qc-0e401d9a` isolated its `7.6 → 22.5 s` shift to `resetConflicts_()` and `core.cc` restoring `weights[v]` and percolating `v` back up (without bumping `activityLB`). However, across all 60 instances, maintaining strict heap validity (`46/60`, PAR-2 174.83 s, 54.67 T) cleanly beat the non-valid-heap cache (`45/60`, PAR-2 184.86 s, 56.86 T).
- [x] **Post-cache WMaxCDCL hot-path profile (`-acdc-lk-cache`, 8 s macOS `sample`):**
  - `orderHeapLookahead` dropped from **81.5% → 35.0%** (`ising2.5-100_5555`), **21.5% → 5.2%** (`mpe-40-5-n10`), **32.3% → 12.9%** (`maxcut-bca71b50`), **10.4% → 8.1%** (`asp-63c5572d`).
  - Remaining dominant hotspots for any future solver-level track: **`propagateForLK()`** (BCP inside lookahead: 51.4% on Max-Cut, 38.1% on ASP, 31.9% on Ising, 18.3% on MPE) and **`sattime` local search** (`my_unsatisfy_clauses` / `my_satisfy_clauses` / `check_implied_clauses`: **61.8%** of early search on `mpe-40-5-n10`).
- [x] **Tests, fuzz configs, docs, and exactness gate:** Added Phase 4 identity/exactness tests (`-acdc-lk-order` vs. `-acdc-lk-cache`) to `solver/tools/tests/test_wlazy_eval.py`, 5 configs to `solver/tools/fuzz_configs_wmaxacdc.txt`, and documentation to `solver/wmaxacdc/FORK.md`. Kept `-acdc-lk-cache` opt-in (`false` by default) pending user decision on making `-acdc-lk-cache` default ON under `-acdc-lazy` (46/60 PAR-2 174.83 s vs. `H3a_pre` 47/60 PAR-2 177.75 s).

#### Phase 5 — Unweighted Backport (`MaxACDC`, COMPLETED — ready for timed benchmarks)
- [x] **Backport proven `WMaxACDC` wins to `solver/maxacdc/`:** Ported `H0` (`lazyMaxWatchedVar` $O(1)$ soft/aux skip), bottom-up recovery safety (`lazyResetForRecover()`), `H2` (`-acdc-lazy-pre-lk`, default on), `H1a` (`-acdc-lazy-lk`, default on, 1-bit `lazyLkTouched` probe gating in `lookahead_()` + `furtherLookahead3()`, `CRef_Core` support in `simplelookback`/`learnIsetClause`/`lookbackResetTrail`), `H3a_pre` (`-acdc-lazy-pre-prop`, default on, zero-clause lazy unit propagation in `getSoftLitIncompatibilities()` + `failedLiteralDetection()` with `getUIPs` `CRef_Core` fallback), default `-acdc-lazy-promote=0`, and lookahead prefix cache (`-acdc-lk-order` / `-acdc-lk-cache` over `orderHeapAuxi`). Verified with unit tests (`test_lazy_eval.py`, including bit-for-bit `-acdc-lk-order` vs. `-acdc-lk-cache` identity), plain MaxCDCL identity check, debug fuzzing, and ASan/UBSan sweeps. Ready for unweighted benchmarks once plugged in.

---

## Fixed Evaluation Protocol

1. **Exactness gate (required before any benchmark):** Debug build (`lazyVerifyNoneViolated()` ON) + ASan/UBSan brute-force fuzzing (`fuzz.py`), heavy 64-bit stress (`stress_wlazy.py`), unit tests (`test_wlazy_eval.py`), and plain WMaxCDCL identity check (`c41_identity.py`).
2. **Fast dev screen:** 18-instance / 15-family weighted sample at 30 s (`scratch/wlazy_profile_sample.csv`) — or a targeted subset of the 60-instance set when screening CDCL-heavy families.
3. **Decision gate:** 60-instance / 25-family weighted benchmark at **300 s CPU** on 4 cores (`scratch/bench_wlazy_60.py`, baseline in `scratch/wlazy_bench60.csv`), comparing **Solved**, **PAR-2**, **Plain-common sum**, **Total Instructions**, **Max RSS**, and **0 optimum mismatches**.
4. **Rule:** Test one hypothesis at a time behind a CLI toggle; record a clear **Keep / Iterate / Drop** verdict before moving on.

---

## Completed Experiment Log (Phases 0–2)

### Dev Baseline Reference (18 instances, 30 s limit)

| Config | Solved | PAR-2 | 9-plain sum | Total Instr | Max RSS | Notes |
|---|---:|---:|---:|---:|---:|---|
| `plain` (WMaxCDCL 2026) | 9/18 | 32.59 s | 46.66 s | 2.94 T | 600.1 MiB | Unmodified baseline |
| `eager` (`-acdc-encode`) | 10/18 | 29.84 s | 41.99 s | 2.56 T | 237.2 MiB | Full eager ACDC encoding |
| `preH0_K0` (Step 1 lazy) | 10/18 | 30.34 s | 45.97 s | 2.60 T | 268.2 MiB | Exact 64-bit/128-bit conflict-only lazy |

### H0 — Remove `getrusage` overhead & skip non-watched variables
- **Change:** Removed per-call `cpuTime()` syscall from `lazyCheck()`; tracked `lazyMaxWatchedVar` so soft/aux variables (`var > lazyMaxWatchedVar`) skip watch lookups in $O(1)$.
- **Result (`H0_K0`):** 10/18, PAR-2 30.46 s, Total Instr **2.50 T** (down from 2.60 T), Max RSS 252.9 MiB. On `ht-4bcbd886`, `lazyCheck` CPU halved (**7.0% → 3.4%**, `getrusage` **3.2% → 0.0%**). On `haplo-1349`, instructions dropped **−30.8%** for identical conflicts.
- **Verdict:** **DONE — KEEP (always on).**

### H2 — Pre-lookahead lazy conflict check (`-acdc-lazy-pre-lk`)
- **Result (`H02_K0`):** **11/18**, PAR-2 **28.88 s**, Max RSS **251.7 MiB**. Solved `mpe-40-5-n10` (29.41 s); improved `maxcut` (4.49→3.23 s) and `ising3.0-100` LB (198k→298k).
- **Verdict:** **DONE — KEEP (default ON with `-acdc-lazy`).**

### H1 (Iteration 1 → H1a + H1b) — Lookahead integration
- **H1v1 (ungated `-acdc-lazy-lk`):** 10/18, PAR-2 30.43 s — extracted useful `lk_cores`/`lk_units` (`ramsey` 5.30 s, `t3g5` 3.76 s), but called `lazyCheck(true)` 86M–320M times on probes touching only soft/aux vars. **Iterated → H1a.**
- **H1a (1-bit `lazyLkTouched` probe gating):** **11/18**, PAR-2 **28.54 s**, 9-plain sum **46.45 s** (faster than `plain` 46.66 s). Slashed `lk_checks` by 22×–880× (`ising2.5-100`: 319.5M→0.70M, 99.8% skipped). **Verdict: DONE — KEEP (default ON with `-acdc-lazy`).**
- **H1b (`-acdc-lazy-lk-prop`):** 11/18, PAR-2 28.75 s, 9-plain sum 49.68 s. Fastest on `mpe-40-5-n10` (27.58 s) and `miplib` (7.02 s), but net slightly slower (`ramsey` 5.10→7.46 s, `t2g15` 2.51→3.25 s, `lk_checks` 3× higher on `mpe-30-6`). **Verdict: DONE — KEEP BEHIND TOGGLE (OFF BY DEFAULT).**

### H3a & H3b — Pre-search simplification visibility
- **H3b (`-acdc-lazy-bin`):** 10/18 at 30 s (PAR-2 29.96 s); **45/60 at 300 s (PAR-2 194.94 s)**. Strong localized wins on `quantum` (15.2 s), `mpe-30-6` (12.4 s), `t2g20_6666` (58.0 s), and `haplo` (4.0 s), but extra binary clauses hurt `ht-4bcbd886` (141.4 vs 29.2 s), `staff-b84af991` (TO vs 254.8 s), and `ising2.5-100_5555` (TO vs 183.3 s). **Verdict: DONE — KEEP BEHIND TOGGLE (OFF BY DEFAULT).**
- **H3a (`-acdc-lazy-pre-prop`):** 11/18 at 30 s (PAR-2 28.70 s, only config solving `ht-4bcbd886` in 29.3 s); **47/60 at 300 s (PAR-2 177.75 s, Plain-41 sum 2268.8 s, Instr 57.13 T, Max RSS 1099 MB)**. Beat `eager` +2/−0 solved and −14.3 s PAR-2 with 2.16× lower peak RSS; beat `H1a_K0` +1/−0 solved and −15.1 s PAR-2; beat `plain` +7/−1 solved (−26.9% PAR-2, 18–2 on >20% & >3 s speedups). **Verdict: DONE — PROMOTED TO DEFAULT OF `-acdc-lazy` (`e09b9f6`).**
