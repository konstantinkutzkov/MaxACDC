# Weighted Lazy ACDC (`wmaxacdc`) — Engineering Plan & Experiment Log

This document tracks the hypotheses, verdicts, and phased roadmap for lazy ACDC constraint evaluation in `solver/wmaxacdc/`.

**Fixed evaluation protocol:**
- **Exactness gate (required before any benchmark):** debug build (`lazyVerifyNoneViolated()` ON) + ASan/UBSan brute-force fuzzing (`fuzz.py`), heavy 64-bit stress (`stress_wlazy.py`), unit tests, and plain WMaxCDCL identity check (`c41_identity.py`).
- **Dev benchmark:** 18-instance / 15-family weighted sample, 30 s CPU limit (`scratch/wlazy_profile_sample.csv` baseline). Every experiment compares against `plain`, `eager`, and the current best lazy config on **Solved**, **PAR-2**, **9-plain sum**, **Total Instructions**, and **Max RSS**.
- **Rule:** Test one hypothesis at a time behind a CLI toggle; record a clear **Keep / Iterate / Drop** verdict before moving on.

---

## Baseline Reference (18 instances, 30 s limit)

| Config | Solved | PAR-2 | 9-plain sum | Total Instr | Max RSS | Notes |
|---|---:|---:|---:|---:|---:|---|
| `plain` (WMaxCDCL 2026) | 9/18 | 32.59 s | 46.66 s | 2.94 T | 600.1 MiB | Unmodified baseline |
| `eager` (`-acdc-encode`) | 10/18 | 29.84 s | 41.99 s | 2.56 T | 237.2 MiB | Full eager ACDC encoding |
| `preH0_K0` (Step 1 lazy) | 10/18 | 30.34 s | 45.97 s | 2.60 T | 268.2 MiB | Exact 64-bit/128-bit conflict-only lazy |

---

## Completed Experiments & Verdicts

### H0 — Remove `getrusage` overhead & skip non-watched variables
- **Change:** Removed per-call `cpuTime()` syscall from `lazyCheck()`; tracked `lazyMaxWatchedVar` so soft/aux variables (`var > lazyMaxWatchedVar`) skip watch lookups in $O(1)$.
- **Result (`H0_K0`):** 10/18, PAR-2 30.46 s, Total Instr **2.50 T** (down from 2.60 T), Max RSS 252.9 MiB. On `ht-4bcbd886`, `lazyCheck` CPU halved (**7.0% → 3.4%**, `getrusage` **3.2% → 0.0%**). On `haplo-1349`, instructions dropped **−30.8%** for identical conflicts.
- **Verdict:** **DONE — KEEP (always on).**

### H2 — Pre-lookahead lazy conflict check (`-acdc-lazy-pre-lk`)
- **Hypothesis:** Checking lazy constraints *before* `lookaheadQscore()` avoids wasted lookahead rounds whenever BCP already violates a lazy constraint.
- **Result (`H02_K0`):** **11/18**, PAR-2 **28.88 s** (best so far, beating `eager` 10/18 / 29.84 s), Max RSS **251.7 MiB**.
  - Wins: solved `mpe-40-5-n10` (29.41 s, only config to solve it), `maxcut` 4.49→3.23 s (−30% instr), `t2g15` 2.38→2.28 s, `mpe-30-6` 19.71→19.08 s, `ising3.0-100` LB 198k→298k.
  - Tradeoff: search-order regressions on `t3g5` (3.64→5.30 s) and `miplib` (6.03→8.74 s) because skipping lookahead skipped a few lookahead cores/units.
- **Verdict:** **DONE — KEEP (net win; current lazy baseline to beat).**

### H1 (Iteration 1) — Conflict-only lazy check inside lookahead (`-acdc-lazy-lk`)
- **Hypothesis:** Running `lazyCheck(true)` inside `moreLookahead()` / `lookaheadMultilocks()` lets lazy constraints directly extract lookahead cores (`lk_cores`) and units (`lk_units`).
- **Result (`H1v1_K0`):** 10/18, PAR-2 30.43 s, Total Instr 2.54 T, Max RSS 283.1 MiB.
  - Wins: `ramsey` dropped to **5.30 s** (−25% instr); `t3g5` recovered 5.30→3.76 s (1,957 `lk_confl`); `maxcut` extracted 1,895 `lk_confl` (3.51 s); `gen-ising-0` extracted 2,583 lookahead cores.
  - Why Iteration 1 fell short: called `lazyCheck(true)` **86M–320M times** on probes that only touched soft/aux variables (`mpe-40-5`: 86.3M calls, `0` conflicts → nudged 29.41 s over 30 s).
- **Verdict:** **ITERATED → H1a + H1b below.**

### H1a — Zero-cost lookahead probe gating (`lazyLkTouched`)
- **Change:** Set a 1-bit flag `lazyLkTouched` in `uncheckedEnqueueForLK()` / `uncheckedEnqueueForLKMultilocks()` only when `var <= lazyMaxWatchedVar`; skip `lazyCheck(true)` completely and advance `lazyQhead = trail.size()` otherwise (verified by debug runtime assertions on every skipped probe; 100% semantically identical to `H1v1`).
- **Exactness gate:** 12,060 debug fuzz runs + 4,040 ASan/UBSan fuzz runs + 340 heavy 64-bit stress runs + unit tests + 0/36 benchmark mismatches: **0 failures**.
- **Result (`H1a_K0`):** **11/18**, PAR-2 **28.54 s** (new best across all configs: beats `plain` 32.59 s, `eager` 29.84 s, `H02_K0` 28.88 s), 9-plain sum **46.45 s** (5.0 s faster than `H02_K0`'s 51.44 s and faster than `plain`'s 46.66 s!), Max RSS 293.5 MiB.
  - Slashed `lk_checks` by **22×–880×** (`ising2.5-100`: 319.5M→0.70M, 99.8% skipped; `mpe-40-5`: 86.3M→1.70M, 98.1% skipped → solved in **28.56 s**).
  - Beat `H02_K0` across almost all solved instances: `ramsey` **5.10 s** (fastest of all configs), `t3g5` **3.53 s** (fastest of all configs), `mpe-30-6` **18.68 s**, `mpe-40-5` **28.56 s**, `miplib` **7.27 s**, `haplo` **0.79 s**.
- **Verdict:** **DONE — KEEP (new champion baseline: `-acdc-lazy -acdc-lazy-lk`).**

### H1b — Lazy unit propagation inside lookahead (`-acdc-lazy-lk-prop`)
- **Hypothesis:** Forcing unit literals (escape-forcing via 2-escape watching for `bound < 0`, term-forcing via `watchW >= needSafe + watchMaxW` for `bound >= 0`) inside `moreLookahead()` / `lookaheadMultilocks()` using an ephemeral per-probe reason arena (`CRef_LazyPropMin..CRef_Lazy`) would expose more lookahead cores/units than conflict-only H1a.
- **Exactness gate:** Included in the same 16,440+ brute-force / sanitizer / stress gate: **0 failures**.
- **Result (`H1b_K0`):** **11/18**, PAR-2 **28.75 s** (vs `H1a_K0` **28.54 s**), 9-plain sum **49.68 s** (vs `H1a_K0` **46.45 s**), Total Instr 2.67 T (vs 2.62 T), Max RSS 295.1 MiB.
  - Active and effective on some instances: fired 32k–63k term propagations on Ising/Max-Cut and 1.3k–2.0k escape propagations on MPE; fastest overall on `mpe-40-5-n10` (**27.58 s**, −9.6% instr) and improved `miplib` (7.27→**7.02 s**, −12% instr).
  - Net slightly slower than `H1a_K0`: hurt `ramsey` (5.10→7.46 s, +61% instr), `t2g15` (2.51→3.25 s, +23% conflicts), and `mpe-30-6` (18.68→20.29 s, `lk_checks` tripled 2.37M→7.03M from 2-escape watching + fixpoint loop). Still `0` propagations on `causal-a92a`, and cannot touch pre-search LB gaps (`ising2.5`/`ising3.0`).
- **Verdict:** **DONE — KEEP BEHIND TOGGLE (OFF BY DEFAULT).** Phase 1 is now cleanly closed with **`H1a_K0`** as the winner; H1b's verified unit-forcing logic can be reused cheaply in Phase 2 (`H3a`, where pre-search `simplePropagate` needs no reason clauses).

### H3b — Pre-search 0-aux binary implicates (`-acdc-lazy-bin`)
- **Change:** Inside `lazyInit()` (before soft literals, `simplifyOriginalClauses`, `findIndependentSets`, `findAMOs`, `failedLiteralDetection`, and `saveClausesAndSoftLits`), emit deduplicated 0-aux 2-literal implicates for `1-escape bound < 0` (`|E| <= 32`) and `0-escape` heavy single terms `w_t > bound`, peeling covered terms and retiring fully represented constraints.
- **Exactness gate:** 12,072 debug fuzz runs + 4,048 ASan/UBSan fuzz runs + 340 heavy 64-bit stress runs + unit tests + 400/400 plain identity checks + 0/54 benchmark mismatches: **0 failures**.
- **Result (`H3b_bin` on `H1a_K0`):** 10/18 at 30 s, PAR-2 29.96 s, 9-plain sum 46.91 s, Max RSS 290.3 MiB.
  - Major wins: **`mpe-30-6`** dropped 18.68→**12.46 s** (−33% time, −50% conflicts, beating `eager` 15.14 s using only 97 binary clauses and retiring all 84 constraints); **`ising2.5-100`** LB jumped 446,805→**500,862** (66 binary clauses vs `eager`'s 6,219); **`ising3.0-100`** LB jumped 297,870→**381,884** (90 binary clauses vs `eager`'s 3,160); `gcol` 3.60→**3.39 s**.
  - Regressions: `mpe-40-5-n10` shifted 28.41→42.27 s (60 s check, crossing the 30 s cliff); `t3g5` 3.53→4.14 s; `haplo` 0.79→0.92 s (4,221 binary clauses).
- **Verdict:** **DONE — KEEP BEHIND TOGGLE (strong finalist for Phase 4 broader/longer eval; huge wins on MPE-30 and Ising LBs, mixed at 30 s due to MPE-40 cliff).**

### H3a — Lazy unit propagation in pre-search probing (`-acdc-lazy-pre-prop`)
- **Change:** Reused our verified 2-escape / `watchW >= needSafe + watchMaxW` unit-forcing engine inside `findAMOs()` (`simplePropagateForAMO`) and `failedLiteralDetection()` (`simplePropagate` + `getUIPs` `CRef_Lazy` fallback), with zero clauses added and no reason allocation. *(Auditing during verification confirmed `findIndependentSets()` / `mapIsets()` must remain hard-clause-only because `sattime()` local search does not see lazy constraints; also fixed a latent `trimSoftLiterals(true)` edge case in `InitAndRecover.cc` when `findAMOs()` finds a failed literal after overlapping `isets`, saved as `wlazy-h3a-trim-pborder.wcnf`.)*
- **Exactness gate:** Included in the same 16,460+ brute-force / sanitizer / stress gate: **0 failures**.
- **Result (`H3a_pre` on `H1a_K0`):** **11/18** at 30 s, PAR-2 **28.70 s** (nearly tied with `H1a_K0`'s 28.54 s), 9-plain sum 46.83 s, Max RSS 291.7 MiB.
  - Major wins: **solved `ht-4bcbd886` in 29.28 s** (186.6G instr — the *only* config to solve it; `plain`, `eager`, `H1a`, `H3b`, `H3ab` all time out even at **60 s**!); fastest overall on **`t2g15_5555` (2.12 s)** and **`maxcut-f7cb` (2.91 s)**.
  - Regressions: `mpe-40-5-n10` shifted 28.41→41.08 s (60 s check); `t3g5` 3.53→4.90 s; `mpe-30-6` 18.68→20.49 s.
- **Combined (`H3ab_both`):** 10/18 at 30 s, PAR-2 29.95 s, 9-plain sum 46.60 s; keeps `mpe-30-6` **12.46 s**, `maxcut` **2.91 s**, `gcol` **3.32 s**, and `ising` LBs (501k / 382k), but inherits `H3b`'s `mpe-40-5` (42.35 s) and `ht` (TO at 60 s, 1,300 binary clauses).
- **Verdict:** **DONE — PROMOTED TO NEW CHAMPION DEFAULT** after the 60-instance × 300 s evaluation below (`-acdc-lazy -acdc-lazy-lk -acdc-lazy-pre-prop -acdc-lazy-promote=0`).

### Broad Validation Checkpoint — 60 Instances × 25 Families, 300 s CPU Limit (4 cores)
- **Setup:** 60 genuinely challenging weighted instances (10 Ising, 10 MPE, 4 Highschool, 3 Max-Cut, 3 Ramsey, plus 30 instances across 20 MSE weighted families; `scratch/wlazy_bench60.csv`), 5 configs × 60 = 300 runs, **0 optimum mismatches**.

| Config | Solved | PAR-2 | Plain-41 sum | All-39 sum | Total Instr | Max RSS |
|---|---:|---:|---:|---:|---:|---:|
| `plain` (WMaxCDCL 2026) | 41/60 | 243.02 s | 3181.1 s | 2826.3 s | 85.58 T | 1715.1 MB |
| `eager` (`-acdc-encode`) | 45/60 | 192.05 s | 2316.6 s | 1716.6 s | 57.37 T | 2378.7 MB |
| `H1a_K0` (`-acdc-lazy -acdc-lazy-lk`) | 46/60 | 192.88 s | 2554.9 s | 2157.7 s | 62.44 T | 1129.9 MB |
| **`H3a_pre`** (`H1a_K0 + -acdc-lazy-pre-prop`) | **47/60** | **177.75 s** | **2268.8 s** | 1871.3 s | **57.13 T** | **1098.9 MB** |
| `H3b_bin` (`H1a_K0 + -acdc-lazy-bin`) | 45/60 | 194.94 s | 2421.3 s | 2023.0 s | 61.27 T | 1069.0 MB |
| *VBS (union of all 5)* | *48/60* | *163.05 s* | — | — | — | — |

- **Decisive conclusions:**
  - **`H3a_pre` is the clear single winner:** solves **47/60** (1 shy of the 5-config oracle VBS of 48/60!), beats `eager` **+2 / −0 solved** (`asp-63c5572d`, `staff-b84af991`), **−14.3 s PAR-2**, lower Plain-41 sum, lower total instructions, and **2.16× lower peak RSS** (1099 MB vs `eager` 2379 MB on `rail`).
  - Beats `H1a_K0` (**+1 / −0 solved**, −15.1 s PAR-2, 11–4 on >20% & >3 s wins) and `H3b_bin` (**+2 / −0 solved**, −17.2 s PAR-2).
  - Beats `plain` **+7 / −1 solved** (**−26.9% PAR-2**, **−28.7% Plain-41 sum**, 18–2 on >20% & >3 s wins). The only solved-count loss vs `plain` is `mwcb-b7ff548e` (241.4 s vs TO for *all* 4 ACDC configs including `eager`), and the only non-trivial runtime regressions vs `plain` are `maxcut-bca71b50` (148.8 vs 89.6 s) and `haplo-9abeff7f` (9.5 vs 4.6 s).
  - `H3b_bin` stays **OFF by default** (wins nicely on `quantum` 15.2 vs 32.1 s, `t2g20_6666`, `mpe-30-6`, `haplo`, but drops `ising2.5-100_5555` and `staff-b84af991` and hurts `ht-4bcbd886` 141.4 vs 29.2 s).

---

## High-Level Roadmap (Ordered Phases)

### Phase 1 — Finish Lookahead Integration (H1a + H1b) — **COMPLETED**
- `H1a` (**KEEP** — base component).
- `H1b` (**OFF BY DEFAULT**).

### Phase 2 — Pre-Search Simplification Visibility (H3b + H3a) — **COMPLETED**
- `H3a` (**KEEP — NEW CHAMPION DEFAULT**: **47/60, PAR-2 177.75 s** at 300 s, beating `plain`, `eager`, `H1a_K0`, and `H3b_bin` with 0 solved-count losses vs any ACDC variant and 2.16× lower peak RSS than `eager`).
- `H3b` (**OFF BY DEFAULT** — localized wins on `quantum`/`t2g20_6666`, net worse overall at 300 s).

### Phase 3 — CDCL Search, Recovery & Clause Quality (H4, H5, H6) — **NEXT**
Only after Phases 1–2 stabilize:
- **H4 — Recovery persistence & lean promotion:** Persist promotion stats across `cancelUntilBeginning()` recoveries and restrict promotion to compact/binary clauses (Step-1 `K=2` hurt `t2g15`, `t3g5`, `miplib` due to multi-literal clause bloat).
- **H5 — Weighted conflict cover synthesis:** Test Min-MaxLevel + Heaviest-First cover selection for shorter / lower-LBD learnt clauses.
- **H6 — Fast binary-only escape probing in `encInit`:** Tightly-capped 2-lit escape refutation to recover free root units (e.g., on `haplo`, `ht`, `miplib`).

### Phase 4 — Broad Validation & Solver-Level Bottlenecks
- **Broad weighted benchmark:** Run the final lazy configuration vs. `plain` and `eager` across the full weighted MSE benchmark suite (not just the 18-instance dev sample).
- **WMaxCDCL lookahead heap optimization (optional, separate track):** Address `orderHeapLookahead` pop/re-insert churn (~59–74% CPU on dense Ising) once the lazy ACDC design is settled.
