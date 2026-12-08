# Dual-Role Lazy Dominance and the `planning-hplus` Primal–Dual Breakthrough

Paper notes documenting **Dual-Role Lazy Dominance** (commit `df4fe02` in unweighted `MaxACDC`, default ON under `-acdc-lazy`) and the striking `>1,000×` speedup observed on `planning-hplus` (`visitall` delete-relaxation $h^+$ instances) in MSE 2026 Exact Unweighted (`3,600 s` limit). Companion to [paper_harmful_constraints.md](paper_harmful_constraints.md), which diagnosed the SAT-witness pruning pathology that motivated this design.

---

## 1. Core Idea: Dual-Role Dominance

Traditionally, optimality-preserving dominance constraints (Lemma 2.4′ / Corollary 4) are used purely **negatively** (as pruning cuts): either baked permanently into the CNF (eager encoding) or checked eagerly before every branching decision and lookahead probe (eager lazy ACDC, `e840b68`). As shown in [paper_harmful_constraints.md](paper_harmful_constraints.md), eager negative enforcement creates a fundamental tension:

- On **unsatisfiable (lower-bound) queries**, pruning dominated subtrees accelerates refutation (`1.5×`–`2.7×` fewer conflicts on `idx=471` and `idx=24`).
- On **satisfiable (incumbent-finding) queries**, pruning valid non-canonical or stepping-stone solutions can severely delay finding feasible models (`2.4×`–`8.9×` more conflicts on `idx=24`, and worse anytime `UB` on `idx=52` and `idx=9`).

**Dual-Role Lazy Dominance** resolves this tension with **zero magic thresholds, zero adaptive schedules, and zero solver resets** by exploiting the two complementary roles of the *same* lazy Lemma 2.4′ dominance relation—mirroring CDCL's own philosophy (*greedy forward search + learning on backtrack*):

1. **Primal Role — Constructive Model Polishing (`-acdc-lazy-polish`, default ON):**
   Whenever CDCL finds a feasible model $x \models H$ (`UB = falseLits.size()`), instead of relying on CDCL conflicts to forbid dominated assignments during search, `lazyPolishModel()` ([AcdcLazy.cc](../maxacdc/code/core/AcdcLazy.cc#L2090-L2163)) scans the pure single-variable Lemma 2.4′ constraints (`c.flags & 4`: full hard/soft neighborhood present, not a pair-swap or lifted constraint) for up to 8 linear passes. Whenever a variable currently sits at its non-preferred value $\neg \ell_v$, every hard escape clause containing $\neg \ell_v$ is already satisfied by another literal in $x$, and flipping $v \to \ell_v$ yields a **strict** objective improvement $\Delta = \text{total} - \text{strictBound} > 0$, it flips $v$ directly in `model[]` and tightens `UB -= delta`.
   - **Exactness:** Every executed flip preserves feasibility ($x' \models H$) and strictly lowers exact cost ($\mathrm{cost}(x') = \mathrm{cost}(x) - \Delta$). Because `model[]` is updated in place and `o` is printed from the polished `UB`, soundness holds unconditionally without invalidating any learnt clause or solver state. (If polishing drops `UB` to `0`, `search()` returns `l_False` rather than `l_True` so `solve_()` reads the polished `UB` and `model[]` rather than the stale pre-polish `falseLits.size()`.)
   - **Cost:** Linear in the active constraint table, running only once per improving incumbent (typically `< 5 ms`).

2. **Dual Role — Conflict-Gated ("On-Backtrack") Dominance Learning (`-acdc-lazy-on-conflict`, default ON):**
   During forward greedy descent and inside lookahead (`lookahead()`, `lookahead_()`, `furtherLookahead3()`), lazy dominance checks are **not** run (`checkDomAfterBacktrack = false`, [Solver.cc](../maxacdc/code/core/Solver.cc#L5467-L5507)). Forward branching enjoys the full uncompressed solution density of $H$. Only when CDCL hits a **real conflict** (hard, soft, or lookahead) and backtracks does it set `checkDomAfterBacktrack = true` ([Solver.cc](../maxacdc/code/core/Solver.cc#L5571), [L5645](../maxacdc/code/core/Solver.cc#L5645)), invoking `lazyCheck(false, true)` on the surviving trail after `lPropagate()`. If the surviving prefix is already dominated, a dominance conflict clause is learned immediately and cascades upward on the next backtrack until the trail is dominance-clean, after which unconstrained forward descent resumes.
   - **Why this aligns with UNSAT vs. SAT:** Easy SAT descents encounter few conflicts and remain unpruned; hard UNSAT/bound refutations conflict continuously, activating dominance learning automatically where pruning pays off.

*(Accompanied in `df4fe02` by two clean soundness/hygiene fixes: guarding `equivLits` in `failedLiteralDetection()` via two-step `seen2` marks so only pure-$H$ equivalences are permanently substituted while preserving $H \wedge \mathrm{Dom}$ level-0 units; and restoring bit-for-bit `plain` identity on zero-ACDC instances.)*

---

## 2. The Shocking Case Study: `planning-hplus` (`visitall`)

In the MSE 2026 unweighted 3,600 s benchmark, `idx=69` (`visitall-sat14-strips-pfile62.wcnf`) and `idx=197` (`visitall-sat14-strips-pfile55.wcnf`) produced a dramatic **`>1,000×`** speedup over plain `MaxCDCL` and **`>220×`** speedup over eager lazy `MaxACDC` (`e840b68`):

| Instance (`idx`, hash) | $V$ | $H$ | $S$ | Exact OPT | Plain `MaxCDCL` | Eager `MaxACDC` (`e840b68`) | **Dual-Role `MaxACDC` (`df4fe02`)** |
|---|---:|---:|---:|---:|---:|---:|---:|
| `idx=69` `19a8b79caa` (`pfile62`) | 129,418 | 4,915,284 | 15,124 | **3,843** ($62^2-1$) | **TO 3,600.9 s** (`ub=3912`, `lb=2052`, `164,994` confl) | **OPT 806.1 s** (`41,756` confl, `lc=3100`, `lk=2354`) | **OPT 3.34 s** (`143` confl, `lc=0`, `lk=0`, `pf=256`, `ps=256`) |
| `idx=197` `214b2704c8` (`pfile55`) | 99,308 | 3,457,528 | 11,876 | **3,024** ($55^2-1$) | **TO 3,601.0 s** (`ub=3110`, `lb=2052`, `591,215` confl) | **OPT 498.8 s** (`20,633` confl, `lc=2280`, `lk=1674`) | **OPT 2.24 s** (`140` confl, `lc=0`, `lk=0`, `pf=284`, `ps=284`) |

Logs for `idx=69`: [plain](../results/raw/mse2026_unweighted_3600s_e840b68/0069_19a8b79caa.plain.log), [e840b68](../results/raw/mse2026_unweighted_3600s_e840b68/0069_19a8b79caa.maxacdc.log), [dual-role](../results/raw/mse2026_unweighted_3600s/0069_19a8b79caa.maxacdc.log).

### Independent Exactness Verification (`idx=69`)
Because a `3,600 s TO → 3.34 s OPT` jump naturally raises skepticism, `idx=69` was independently audited from first principles:
1. **Raw WCNF model check:** Evaluating the `v` line from [0069_19a8b79caa.maxacdc.log](../results/raw/mse2026_unweighted_3600s/0069_19a8b79caa.maxacdc.log) against all `4,915,284` hard and `15,124` soft clauses of the raw `.wcnf` gives **`broken_hard = 0`** and **`exact_unsat_soft_cost = 3,843`**, matching the official MSE 2026 metadata optimum (`optimal_cost = 3843`) and `e840b68`'s verified optimum (while finding a distinct optimal plan differing on `20,996` / `16.2%` of variables).
2. **Verifier (`check.py`):** `verify_errors = []`.
3. **Debug build (all `assert`s enabled):** `solver/maxacdc/code/simp/maxacdc` returned `rc = 30`, `o 3843`, `c LB 3843` in `3.57 s` (`lc = 0`, `lk = 0`, `polish_flips = 256`, `polish_saved = 256`).
4. **Full regression/fuzz suite:** `183/183` unit tests pass (`test_lazy_eval.py` + suite) and `4,512` debug fuzz runs across 24 configs (`fuzz_configs_maxacdc.txt`) had `0` failures.

---

## 3. Exact Mechanism: A Primal–Dual Synergy

### 3.1 Domain Structure of `visitall` $h^+$
In AI planning, `planning-hplus` encodes the **optimal delete-relaxation heuristic ($h^+$)** as unweighted partial MaxSAT. For `visitall-sat14-strips-pfileN`, an agent starts on one cell of an $N \times N$ grid and must visit all $N^2 - 1$ remaining cells:
- Every soft clause is a **negative unit clause** $\neg a$ penalizing taking a directed grid move $a = \text{move}(c', c)$ (`15,124 = 4·62·61 − 4` on `pfile62`; `11,876 = 4·55·54 − 4` on `pfile55`).
- Hard clauses encode causal support (every goal cell $c$ must have at least one incoming move: `480` 4-clauses + `7,198` 5-clauses on `pfile62`) and delete-free acyclicity/ordering (`2.49M` binary + `2.41M` ternary clauses, plus `7,686 = 2·(62²−1)` level-0 units).
- Because delete-relaxed plans never erase `visited(c)`, any directed spanning tree of the $N \times N$ grid rooted at the start cell is optimal, with exact cost $N^2 - 1$ (`3,843` for `pfile62`, `3,024` for `pfile55`).

### 3.2 Step-by-Step Trace on `idx=69` (`pfile62`)
1. **Bottom-up doubling (`conflicts 0..11`):** `MaxCDCL` tests `UB = 1, 2, 4, ..., 2048`. All 12 fail immediately (`derivedCost = 4` → `LB = 2,052`), jumping to the first power of two above `3,839`: **`UB = 4,096`**.
2. **Dormant exact lower bound at the root of `UB = 4,096`:** Because each move enters a unique target cell $c$, the incoming-action sets of the $N^2 - 1$ goal cells are mutually disjoint. At decision level 0 of `UB = 4,096`, `MaxCDCL`'s own `lookahead()` packs **`costByLA = 3,839`** disjoint cores (`+ 4 derivedCost = 3,843`)! Crucially, however, because `3,839 < 4,096`, `lookahead()` does **not** refute `UB = 4,096`—the exact lower bound simply sits stored in `costByLA` while search continues.
3. **First feasible model (`conflict 143`):** With unconstrained forward descent (`-acdc-lazy-on-conflict`) and canonical lookahead order (`-acdc-lk-cache`), `MaxACDC` finds a feasible delete-relaxed plan in **`143` conflicts** (`0` lazy conflicts, `0` lazy lookahead conflicts) using `4,095` actions (`cost = 4,099`)—a spanning subgraph containing **`256` redundant extra moves**.
4. **Primal dominance polishing (`< 5 ms`):** `lazyPolishModel()` runs linear passes over the `37,579` strict Lemma 2.4′ constraints (`30,135` single-variable, `22,408` live). Every redundant move $a$ whose removal breaks no hard support/acyclicity clause satisfies a pure single-variable Lemma 2.4′ dominance condition with $\ell_a = \neg a$, `bound = 0`, $\Delta = +1$. Polishing flips **all `256` redundant moves** directly in `model[]`, pruning the spanning subgraph straight to an exact spanning tree and jumping `UB` from **`4,095 → 3,839` (`o 3843`)** in one shot.
5. **Instant primal–dual optimality closure (`0` extra conflicts, `0` extra lookaheads):** Immediately after printing `o 3843`, `search()` backtracks to level 0 ([Solver.cc](../maxacdc/code/core/Solver.cc#L5810-L5817)) and checks:
   ```cpp
   if (falseLits.size() + costByLA >= UB) return l_False;
   ```
   Because level-0 `costByLA = 3,839` was **already** computed in Step 2, `0 + 3,839 >= 3,839` holds immediately—refuting `UB = 3,839` (`c UB=3839 fails, cnfls=143`, `lk: 0`) and proving **`LB = 3,843 == UB`** with **zero additional conflicts and zero additional lookaheads**!

### 3.3 Why Neither Primal CDCL Nor Eager Dominance Alone Achieves This
- **Plain `MaxCDCL`** has the exact same level-0 `costByLA = 3,839` available, but once it finds an incumbent at `UB = 4,096` (`o 4099` on `pfile62`, `o 3349` on `pfile55`), CDCL has no local dominance awareness: it must step `UB` down by `-1` per incumbent via clause learning and lookahead hardening—spending hundreds to thousands of conflicts per redundant move (`187` decrements on `pfile62` → TO at `3,912`; `240` decrements on `pfile55` → TO at `3,110`) and never reaching `3,839` / `3,020` to trigger the dormant `costByLA` cutoff.
- **Eager lazy `MaxACDC` (`e840b68`)** forbids redundant moves negatively via conflicts (`lc = 3,100`, `lk = 2,354` on `pfile62`). That helps enough to solve both instances within an hour (`806.1 s` and `498.8 s`), but still pays two heavy penalties: (a) **SAT-witness pruning** slows reaching the first `UB = 4,096` model by `10×`–`13×` (`143 → 1,847` conflicts on `pfile62`; `140 → 1,478` on `pfile55`), and (b) it still grinds linearly through `~150` intermediate incumbents (`4,003 → 3,843` in `39,909` conflicts; `3,158 → 3,024` in `19,155` conflicts).

---

## 4. Controlled 8-Way Mechanism Ablation

To isolate every factor cleanly (and verify whether lookahead variable tie-breaking `-acdc-lk-cache` played a confounding role), we ran an 8-way ablation (`15 s` CPU cap per config) on `idx=69` and `idx=197`, plus a pure `plain + polish` test (all lazy conflicts, lookahead checks, pre-propagation, and `-acdc-lk-cache` disabled) on `idx=197`, `idx=316`, and `idx=484`:

### 4.1 8-Way Ablation on `idx=69` (`pfile62`) and `idx=197` (`pfile55`)

| Configuration | `idx=69` (`pfile62`, OPT `3843`) | `idx=197` (`pfile55`, OPT `3024`) |
|---|---|---|
| `plain` (`-no-acdc-low-degree`) | `TO >15 s` (`3600 s` TO `ub=3912`; `no u4096` in 15 s) | `TO >15 s` (`3600 s` TO `ub=3110`; `u4096@209`, `o 3349→3239`) |
| `plain + -acdc-lk-cache` (no ACDC) | `TO >15 s` (`u4096@143`, `o 4099→4019`, `4,069` confl) | `TO >15 s` (`u4096@140`, `o 3308→3278`, `6,340` confl) |
| `eager_no_polish` (`e840b68` equiv.) | `TO >15 s` (`806.1 s` full; `u4096@1847`, `o 4003→4002`) | `TO >15 s` (`498.8 s` full; `u4096@1478`, `o 3158→3153`) |
| `dual_no_polish` (on-conflict only) | `TO >15 s` (`u4096@143`, `o 4099→4094`, `243` confl) | `TO >15 s` (`u4096@140`, `o 3308→3304`, `743` confl) |
| `plain + polish_only` (no `lk-cache`, `lc=lk=prep=0`) | *(plain did not reach `u4096` in 15 s)* | **OPT `2.67 s`** (`209` confl, `o 3025→3024`, **`pf=324, ps=324`**) |
| `eager + polish` (`-no-acdc-lazy-on-conflict`) | **OPT `12.89 s`** (`1,847` confl, `o 3843`, **`pf=160, ps=160`**) | **OPT `3.88 s`** (`1,478` confl, `o 3024`, **`pf=134, ps=134`**) |
| **`dual_default` (on-conflict + polish + `lk-cache`)** | **OPT `3.58 s`** (`3.34 s` MSE; `143` confl, **`pf=256, ps=256`**) | **OPT `2.24 s`** (`140` confl, **`pf=284, ps=284`**) |

**Exact factor separation (scientifically important for the paper):**
1. **`-acdc-lk-cache` alone does NOT solve either instance:** Deterministic `(activityLB, var_id)` tie-breaking aligns lookahead with grid order and helps `idx=69` find its first `UB = 4,096` model in `143` conflicts (vs. `134,313` in plain heap order), **but** `plain + -acdc-lk-cache` still stalls descending `4,099 → 4,019 → ...` (and `3,308 → 3,278 → ...` on `idx=197`).
2. **Polishing ALONE delivers a `62×`–`>1,300×` speedup:** Holding `-acdc-lk-cache` fixed, adding polishing to eager `MaxACDC` cuts `idx=69` from `806.1 s → 12.89 s` (`62.5×`) and `idx=197` from `498.8 s → 3.88 s` (`128.6×`). Even with **zero** `-acdc-lk-cache` and **zero** lazy conflicts (`plain + polish_only`), polishing solves `idx=197` in **`2.67 s`** (`324` flips: `3,349 → 3,025 → 3,024`) vs. `3,600 s` timeout on `plain`.
3. **On-conflict dominance multiplies polishing by another `1.7×`–`3.6×`:** Removing eager SAT-phase pruning drops the conflicts to the first `UB = 4,096` witness from `1,847 → 143` (`12.9×`) on `idx=69` and `1,478 → 140` (`10.6×`) on `idx=197`, bringing total solve times down to **`3.34 s`** and **`2.24 s`**.

### 4.2 The Power-of-Two Cliff Prediction (`pfile32` vs. `pfile31`)
Our mechanism makes a sharp, falsifiable prediction: plain bottom-up doubling `MaxCDCL` should be **easy** when $\text{OPT} = N^2 - 1$ sits just below a power of two $2^k$ (leaving few redundant actions in the first feasible model), and **catastrophic** when $2^k - \text{OPT}$ is large—whereas polishing should erase the cliff completely. Testing adjacent grid sizes `pfile32` ($32^2 - 1 = 1023 \approx 2^{10}$) and `pfile31` ($31^2 - 1 = 960$, `64` below $2^{10}$) confirms this immediately (`15 s` cap):

| Instance | OPT vs. $2^k$ | Gap $2^k - (\text{OPT}-4)$ | `plain` | `plain + polish_only` (no `lk-cache`) | `dual_default` |
|---|---|---:|---|---|---|
| `idx=316` `pfile32` | `1023` vs `1024` | **5** | OPT `1.16 s` (`338` confl, `o 1027→1023`) | OPT `1.13 s` (`338` confl, `pf=4`) | **OPT `0.36 s`** (`31` confl, `pf=4`) |
| `idx=484` `pfile31` | `960` vs `1024` | **68** | **TO `>15 s`** (`11,924` confl, `o 1027→993`) | **OPT `1.70 s`** (`793` confl, `pf=66`, `o 961→960`) | **OPT `0.27 s`** (`79` confl, `pf=67`, `o 960`) |

---

## 5. Broader Evidence: Both Roles Pay Off Across Diverse Families

Dual-Role Dominance is **not** a `visitall`-specific trick. Across the `120` paired MSE 2026 unweighted instances completed so far (`mse2026_unweighted_3600s.csv` vs. `mse2026_unweighted_3600s_e840b68.csv`, `3,600 s` limit):

- **3-way overlap (`N = 120`):** `plain` `89` OPT, `e840b68` `90` OPT, **Dual-Role `90` OPT** (`+1 / −0` vs. `plain`, `+0 / −0` vs. `e840b68`).
- **Common OPT CPU sum (`89` instances):** `plain` **`26,010.2 s`**, `e840b68` **`26,480.7 s`** (`+470.5 s` slower than plain due to SAT-pruning regressions), **Dual-Role `23,926.9 s`** (**`−2,553.8 s`** faster than `e840b68`, **`−2,083.3 s`** faster than `plain`).

Crucially, **both halves** of Dual-Role Dominance independently produce large gains on completely different instance families:

| Instance (`idx`, family) | Status | `plain` | `e840b68` (eager) | **Dual-Role (`df4fe02`)** | Active Mechanism |
|---|---|---:|---:|---:|---|
| `idx=69` `planning-hplus` (`visitall`) | OPT `3843` | TO `3,600.9 s` | `806.1 s` | **`3.3 s`** | **Primal** polishing (`256` flips) + on-conflict (`143` confl) → instant `costByLA` closure |
| `idx=133` `planning-hplus` (`pipesworld`) | OPT `15` | `1,812.1 s` | `946.7 s` | **`515.2 s`** | **Dual** on-conflict (`pf=0`, `lc=840`, `lk=0`, `274k` vs `466k`/`714k` confl, `lk_ticks` `26.3B` vs `49.4B`/`89.2B`) |
| `idx=19` `railway-timetabling` | OPT `6150` | `968.4 s` | `1,425.0 s` | **`692.5 s`** | **Both:** reverses `e840` `+457 s` SAT-loss into `−276 s` win over `plain` (`pf=6, ps=6`) |
| `idx=24` `extension-enforcement` | OPT `6` | `1,333.9 s` | `2,765.8 s` | **`1,943.5 s`** | **Dual** + pure-$H$ `equivLits` (`fsblEq 2413→376`, `−822 s` vs `e840`; final UNSAT `UB=6`: `19.6k` vs `47.6k`/`71.5k` confl) |
| `idx=153` `extension-enforcement` | OPT `8` | `962.3 s` | `649.3 s` | **`593.5 s`** | **Dual** on-conflict (`491k` vs `536k`/`572k` confl) |
| `idx=52` `random-maxcut` | TO `3600 s` | `ub = 316` | `ub = 327` | **`ub = 315`** | **Primal** polishing (`pf=48, ps=92`) + on-conflict: eliminates `e840` `ub` degradation, beats `plain` |
| `idx=9` `inconsistency-measurement` | TO `3600 s` | `ub = 213` | `ub = 218` | **`ub = 209`** | **Primal** polishing (`pf=9, ps=9`) + on-conflict: beats both `e840` (`−9`) and `plain` (`−4`) |

---

## 6. Paper Discussion Points & Research Takeaways

1. **Three-generation story of dominance in MaxSAT:**
   - *Gen 1 (Eager CNF encoding):* Permanent auxiliary clauses; strong on sparse/all-soft graphs, high memory/propagation overhead on large industrial formulas, irreversibly prunes SAT witnesses.
   - *Gen 2 (Eager Lazy ACDC):* Eliminates clause/memory blowup (`< 0.1 s` init/rebuild), but still enforces dominance exclusively as negative cuts at every node and lookahead probe—causing SAT-witness pruning (`idx=24`, `idx=19`, `idx=52`, `idx=9`) and slow `-1` incumbent descent (`idx=69`, `idx=197`).
   - *Gen 3 (Dual-Role Lazy Dominance):* Separates dominance into **primal constructive moves** on feasible incumbents and **dual conflict-gated cuts** on backtracks. Requires **zero parameters/thresholds**, preserves complete soundness without solver resets, and is *only* possible because lazy evaluation retains the structured dominance table outside the permanent CNF.
2. **Primal–dual synergy in branch-and-bound MaxSAT:**
   In modern MaxCDCL, core-based lookahead already computes strong level-0 lower bounds (`costByLA`)—yet those bounds remain completely inert until `UB` drops to meet them. Dominance polishing acts as a **sound, formula-derived primal accelerator** (distinct from blind WalkSAT/local search, which broke under dominance cuts on `idx=471` and cannot jump across arbitrary hard neighborhoods without clause-scanning overhead) that collapses redundant primal slack directly into the optimal basin so `MaxCDCL`'s own dual bound closes the instance in zero extra conflicts.
3. **Why conflict-gated learning beats eager node checks even on pure UNSAT workloads (`idx=133`, `idx=24` `UB=6`):**
   Checking dominance only on backtracks avoids burning `lk_ticks` and polluting `learnts_core` with speculative dominance cuts on branches that never conflict, learning dominance clauses only on partial assignments that have already proven relevant to a real conflict (`840` vs. `2,318` CDCL cuts and `0` vs. `1,197` lookahead cuts on `idx=133`, yet `1.84×` faster!).
4. **Immediate extension to weighted partial MaxSAT (`WMaxACDC`):**
   Both mechanisms generalize verbatim to weighted Lemma 2.4′ (`lazyPolishModel` with weighted objective gains $\Delta > 0$, plus conflict-gated dominance learning), and directly address the `idx=471` `quantum-circuit` SAT-pruning / `Satttime` obstruction documented in [paper_harmful_constraints.md](paper_harmful_constraints.md).
