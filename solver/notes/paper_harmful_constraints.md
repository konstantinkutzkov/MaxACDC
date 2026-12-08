# When Dominance Constraints Hurt: Case Studies and Mitigation Ideas (MSE 2026)

Notes for the paper's discussion of limitations, failure modes, and adaptive mitigations for single-flip and pair-swap dominance constraints (Lemma 2.4′ / Corollary 4 / lazy ACDC) in weighted and unweighted partial MaxSAT (`WMaxACDC` vs. `WMaxCDCL` and `MaxACDC` vs. `MaxCDCL`, 3600 s CPU limit, MSE 2026 Exact tracks).

Unlike eager encodings—where large auxiliary clause blowups can degrade propagation speed—lazy ACDC adds negligible raw runtime overhead (`enc_time + init_cpu + rebuild_cpu` typically `< 0.1 s`, and tick throughput matches or exceeds plain `WMaxCDCL`). Yet dominance constraints can still harm search for **structural, algorithmic reasons** even when lazily evaluated. Two distinct mechanisms appeared clearly in our MSE 2026 weighted evaluation.

---

## 1. Sparse-Soft Bit-Vector BMO Instances (`S / V < 1%`)

### Phenomenon
Many industrial weighted MaxSAT encodings (scheduling, routing, continuous function optimization) represent an integer objective in binary (powers-of-two weights on $O(\log W)$ bits) over a massive hard SAT problem: $V \sim 10^5$–$10^6$ variables, $H \sim 10^6$–$5 \times 10^6$ hard clauses, and only $S \approx 9$–$41$ soft unit clauses ($S / V \le 0.03\%$).

Before adding the soft-density gate (`-acdc-min-soft-pct=1`), **100% (7/7) of all $\ge 100\text{ s}$ slowdowns** in our ungated `v3` run (`N = 162`, [mse2026_weighted_3600s_v3_ungated.csv](../results/mse2026_weighted_3600s_v3_ungated.csv)) came from these tiny-soft BMO families:

| Instance (`idx`, hash) | Family | $V$ | $H$ | $S$ | $S / V$ | Plain | Ungated WMaxACDC | Lazy constraints / conflicts |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| `idx=143` `2564d549db` | `job-shop-scheduling` | 386,466 | 2,447,597 | 13 | 0.0034% | 49.8 s | **3,112.8 s** | 217,884 / 129,799 |
| `idx=42` `0e8304e0a2` | `shifted-schwefel` | 377,426 | 1,748,143 | 41 | 0.0109% | 1,326.1 s | **TO (>3,600 s)** | 2,608 / 1,785 |
| `idx=56` `0ac2a16822` | `job-shop-scheduling` | 617,276 | 2,311,081 | 22 | 0.0036% | 2,533.3 s | 3,171.0 s | 8,215 / 2,121 |
| `idx=100` `0c6407a8d7` | `job-shop-scheduling` | 601,396 | 2,236,956 | 22 | 0.0037% | 2,296.9 s | 2,691.3 s | 8,598 / 2,418 |
| `idx=89` `bf26c3d3a3` | `rcpsp` | 718,245 | 5,211,944 | 9 | 0.0013% | 1,353.2 s | 1,706.0 s | 0 / 0 |
| `idx=24` `33238a8b2e` | `traveling-salesman` | 67,981 | 248,726 | 17 | 0.0250% | 2,287.8 s | 2,640.3 s | 33 / 7 |
| `idx=78` `0a3d1882be` | `shifted-rosenbrock` | 179,095 | 733,765 | 41 | 0.0229% | 521.5 s | 696.5 s | 3,004 / 391 |

Similarly, `argumentation-framework-synthesis` ($S / V \in [0.61\%, 1.00\%]$) was consistently ~15% slower ungated (e.g., `idx=25` `0f425a47c1`: 221.8 s → 265.2 s; `idx=114` `1645126bc0`: 319.4 s → 368.7 s).

### Mechanism
When $S \ll V$, over $99\%$ of variables never appear in any soft clause. Every dominance constraint built on them is a **zero-soft pure-hard tie-breaking cut** (`bound = 0`, `pref_confl`): it forces a variable to its preferred value whenever all hard clauses containing the opposite polarity are already satisfied. Because these cuts carry zero objective information, they act purely as static SAT symmetry breaking over hundreds of thousands of auxiliary SAT variables—generating tens of thousands of non-objective conflicts (e.g., `129,799` on `idx=143`), perturbing CDCL clause learning and VSIDS/LRB heuristics, and pruning valid feasible assignments on hard BMO SAT layers.

### Mitigation
A simple, problem-independent syntactic gate (`-acdc-min-soft-pct=1`): activate ACDC only when $100 \cdot S / V \ge 1\%$ (counted directly on parsed input soft clauses $S$ and variables $V$, so it is clause-order invariant), otherwise fall back cleanly to plain `WMaxCDCL` prior to BMO hardening and simplification. In our evaluation this sits in a flat `1%–5%` performance plateau, eliminates 100% of the catastrophic BMO regressions, and keeps ACDC active on `57.6%` (`351/609`) of MSE 2026 weighted instances.

---

## 2. SAT Witness Pruning and Local-Search Obstruction (`quantum-circuit`, `idx=471`)

Even well above the $1\%$ soft-density threshold, dominance constraints can hurt **satisfiable (incumbent-finding) phases** and **local search** while simultaneously helping **unsatisfiable (lower-bound) phases** on the very same instance.

### Case Study: `idx=471` `quantum-circuit` (`a6b7141507`)
- **Formula:** $V = 18{,}617$ (`13,369` post-simp), $H = 104{,}867$ (59,302 binary, 43,236 ternary, 1,515 26-clauses), $S = 1{,}414$ unit soft clauses (weights 3 and 6; $S / V = 7.60\%$), optimum $= 81$.
- **Result:** Plain `WMaxCDCL`: **113.0 s** (`196,246` conflicts) vs. `WMaxACDC`: **584.7 s** (`734,876` conflicts, **5.17× slower**)—the single largest slowdown across `469/609` completed MSE 2026 weighted instances.
- **No implementation overhead:** `enc_time = 0.0159 s`, `init_cpu = 0.0010 s`, `rebuild_cpu = 0.0323 s`. Both solvers spent `92%` of runtime in `WMaxCDCL`'s own lookahead (`lk_ticks`), and `WMaxACDC` had *higher* tick throughput (`117.8M` vs. `91.1M ticks/s`).

### Phase-by-Phase Breakdown
`WMaxCDCL` searches bottom-up (`Starting from BOTTOM`), testing increasing upper bounds until finding a feasible model (`UB = 90`), then descending to the optimum (`81`) and proving `UB = 81` UNSAT. Logs: [0471 plain](../results/raw/mse2026_weighted_3600s/0471_a6b7141507.plain.log), [0471 wmaxacdc](../results/raw/mse2026_weighted_3600s/0471_a6b7141507.wmaxacdc.log).

| Search Phase | Plain `WMaxCDCL` | `WMaxACDC` | Observation |
|---|---:|---:|---|
| **UNSAT LB proofs (`UB = 3, 6, 12, 18, 27, 40, 60`)** | 34,846 conflicts | **18,270 conflicts** | **ACDC was 1.91× faster** proving `LB 60` |
| **SAT phase (`UB = 90` → first witness `o 87`)** | 159,847 conflicts | **556,144 conflicts** | **3.48× more conflicts** + 1.68× more `lk_ticks`/lookahead |
| **Descent `87 → 84 → 81`** | **0 conflicts** (`Satttime`: 4,173 flips) | **147,803 conflicts** (`Satttime`: 0 impr.) | WalkSAT got completely blocked on `WMaxACDC` |
| **Final UNSAT proof (`UB = 81` fails)** | 1,553 conflicts | 2,657 conflicts | Nearly identical |
| **Total** | **113.0 s** (`196k` confl) | **584.7 s** (`735k` confl) | **5.17× slower** |

### Why Dominance Constraints Hurt Here
1. **Pure-hard dominance cuts + equivalence cascading during a SAT phase:**
   Although $S / V = 7.6\%$, `~12,000` of the `13,369` post-simp variables are still pure-hard routing/mapping state variables. All `8,506` lazy constraints were strict (`ns = 0`), and **100% (`3,354 / 3,354`) of lazy conflicts** came from `pref_confl` (`bound = 0`, zero-soft variables; `b0_confl = bpos_confl = wakes_term = 0`), learning short binary/ternary dominance clauses (`avg_lits = 2.26`). These binary clauses repeatedly triggered `WMaxCDCL`'s SCC equivalence substitution (`findEquivLits`): **`37` passes (`fsblEq = 657` merged literals)** on `WMaxACDC` vs. **`5` passes (`fsblEq = 0` during `UB = 90`)** on plain.
   - On the **UNSAT** lower-bound stages (`UB = 3..60`), pruning symmetric subtrees helped substantially (`1.91×` fewer conflicts).
   - On the **SAT** stage (`UB = 90`), pruning valid non-canonical `cost = 87` solutions made hitting *any* first feasible witness much harder (`3.48×` more conflicts), and the extra short dominance clauses nearly doubled `learnts_core` (`46k–61k` vs. `26k`), increasing `lk_ticks` per lookahead by `1.68×` (`72.6k` vs. `43.1k`).
2. **Interaction with hybrid local search (`Satttime`):**
   When `WMaxCDCL` finds an incumbent (`o 87`), it invokes WalkSAT (`Solver::sattime` in `core/sattime.cc`), which loads **`clauses + learnts_core + learnts_tier2`** as hard clauses.
   - On plain `WMaxCDCL`, `Satttime` immediately descended `87 → 84` in 598 flips and `84 → 81` in 4,173 flips, leaving only `1,553` conflicts to prove optimality.
   - On `WMaxACDC`, `learnts_core` contained `46,175` clauses packed with ACDC dominance cuts (plus `576` permanently substituted `eqLits`). Dominance cuts forbid valid non-canonical intermediate states along single-flip improving paths, acting as artificial hard walls in the local-search neighborhood. Consequently `Satttime` found zero improvements (`n = 0`), forcing CDCL to grind an extra `147,803` conflicts (~120 s) to step down `87 → 84 → 81`.

*(A milder instance of the same pattern appeared on `idx=193` `34127542` in `quantum-circuit`: 139.0 s → 227.8 s, with `eqA = 14` vs. `eqP = 9`. Across all 13 `quantum-circuit` instances completed so far, `WMaxACDC` won on 6, tied 1, and lost on 6—showing that the effect is high-variance and driven by the SAT/incumbent-finding phase rather than uniform overhead.)*

### Unweighted Case Study: `idx=24` `extension-enforcement` (`264b42422c`)
An even cleaner UNSAT-win / SAT-loss separation appeared in `2026-exact-unweighted` (where `MaxCDCL` does not even use `Satttime` WalkSAT, isolating pure CDCL SAT-witness pruning):
- **Formula:** $V = 76{,}190$, $H = 148{,}390$, $S = 39{,}900$ ($S / V = 52.4\%$), optimum $= 6$.
- **Result (`e840b68`):** Plain `MaxCDCL`: **1,333.9 s** (`379,432` conflicts, `285.0` confl/s) vs. `MaxACDC`: **2,765.8 s** (`979,914` conflicts, **`355.0` confl/s**, `2.07×` slower). Zero runtime overhead (`init + rebuild = 0.099 s`, `99.992%` lookahead skip rate, `0` watch GCs).
- Logs: [0024 plain](../results/raw/mse2026_unweighted_3600s/0024_264b42422c.plain.log), [0024 maxacdc](../results/raw/mse2026_unweighted_3600s/0024_264b42422c.maxacdc.log).

| Search Phase | Plain `MaxCDCL` | `MaxACDC` (`e840b68`) | Observation |
|---|---:|---:|---|
| **UNSAT LB proof (`UB = 4` fails)** | 449 conflicts | **167 conflicts** | **`MaxACDC` wins 2.69×** |
| **SAT phase (`UB = 8` → `o 7`)** | 275,967 conflicts | **649,161 conflicts** | **2.35× more conflicts** (suboptimal cost-7 witnesses pruned) |
| **SAT phase (`UB = 7` → `o 6`)** | 31,988 conflicts | **283,167 conflicts** | **8.85× more conflicts** (non-canonical optimal cost-6 witnesses pruned) |
| **Final UNSAT proof (`UB = 6` fails)** | 71,477 conflicts | **47,586 conflicts** | **`MaxACDC` wins 1.50×** (~1.88× faster in CPU) |
| **Total** | **1,333.9 s** (`379k` confl) | **2,765.8 s** (`980k` confl) | **2.07× slower** |

**Mechanism:** `MaxACDC` kept `62,913` lazy constraints (including `25,000` Corollary 4 pair-swap constraints) and `failedLiteralDetection()` performed `1.85M` lazy propagations, permanently substituting **`2,345` dominance-derived equivalent literals** (`fsblEq = 2,413`, including `68` soft literals `nbSoftEq = 68`, vs. `1` `eqLit` / `0` `fsblEq` on plain) alongside `2,172` lazy CDCL and `2,427` lazy lookahead cuts. These cuts eliminated both:
1. **Suboptimal stepping-stone witnesses (`cost = 7` at `UB = 8`):** most cost-7 solutions admit a 1-flip or pair-swap improvement and are rejected by dominance cuts; and
2. **Alternative optimal witnesses (`cost = 6` at `UB = 7`):** among many cost-6 optimal models, `plain` succeeds on *any* of them (`32k` confl), while `MaxACDC` is restricted to the small *canonical* subset surviving all dominance constraints and substituted equivalences (`283k` confl).

*(The same pure UNSAT-win / SAT-loss pattern also appeared in the unweighted 300 s pilot on `idx=50` `railway-transport`: `MaxACDC` won `1.57×` on `LB 4` (`12.1k` vs. `19.0k` confl) and `1.37×` on final UNSAT `UB = 5` (`17.2k` vs. `23.6k` confl), while losing `8.1×` on SAT `UB = 8` (`42.1k` vs. `5.2k` confl).)*

---

## 3. Algorithmic Idea: Soundness-Preserving Adaptive SAT-Phase Relaxation

### Exactness Principle (Why Mixing Relaxed SAT and Constrained UNSAT Is 100% Sound)
Let $H$ be the hard clauses and $D$ be a valid optimality-preserving dominance constraint set (so at least one optimal solution $x^*$ of $(H, S)$ satisfies $H \wedge D$). In any iterative upper/lower-bound MaxSAT solver:
- **Any SAT query** at bound `UB` may be solved against **any relaxation** $H \subseteq \mathcal{F} \subseteq H \wedge D$ (in particular, plain $H$ with dominance cuts suspended). If a model $x \models \mathcal{F}$ with $\mathrm{cost}(x) < \mathrm{UB}$ is found—even if $x \not\models D$ (a suboptimal stepping-stone or a non-canonical optimal solution)—it is a genuinely feasible model of $H$ and **validly tightens** $\mathrm{UB} \leftarrow \mathrm{cost}(x)$.
- **Any UNSAT query** at bound `UB` may be solved against **full** $H \wedge D$. Even if the current incumbent $x$ with $\mathrm{cost}(x) = \mathrm{UB}$ violated $D$, refuting $(H \wedge D \wedge [\mathrm{cost} < \mathrm{UB}])$ **validly proves** no solution of $H$ has cost $< \mathrm{UB}$: if any model of $H$ had cost $< \mathrm{UB}$, then a canonical optimal solution $x^* \models H \wedge D$ would also have cost $\le \mathrm{UB} - 1$, contradicting UNSAT.

Crucially, **lazy evaluation uniquely enables this** whereas eager CNF encoding cannot: eager encoding bakes $D$ permanently into $H$, destroying non-canonical SAT witnesses for the entire run, whereas lazy ACDC keeps $D$ outside the permanent clause database.

### Concrete Design Mechanisms (To Evaluate Once Full Unweighted Results Complete)
1. **1-bit dominance-taint tracking on learnt clauses (`domDerived`):**
   - Tag every conflict clause synthesized directly from a lazy dominance cut with `domDerived = 1`, and propagate the bit during 1-UIP conflict analysis whenever any clause on the resolution chain has `domDerived = 1` (pure $H$-implied learnts remain `domDerived = 0`).
   - **Immediate payoff for `Satttime` / local search:** `sattime()` ignores `domDerived` clauses and loads only pure hard clauses/learnts, eliminating WalkSAT neighborhood walls (as on `idx=471`) with 100% soundness.
   - **Reversible relaxation during SAT phases:** When entering a relaxed SAT phase, the solver can suspend lazy dominance checks *and* temporarily skip/deactivate `domDerived` learnt clauses (while keeping all `domDerived = 0` hard learnts!), restoring the full uncompressed solution density of $H$ without losing standard CDCL learning.
2. **Phase-coupled or stall-triggered relaxation schedule:**
   - **Alternating phases (parameter-free):** Toggle lazy dominance checks ON during one search phase (e.g., LRB) and OFF during the alternate phase (e.g., VSIDS) when searching with an open gap, or only after a `UB` query exceeds a stall threshold without improving `UB` or proving UNSAT. This bounds worst-case SAT witness slowdown while preserving full UNSAT dominance pruning.
   - **Wait-for-incumbent / pure-hard deferral:** Optionally defer pure-hard (`bound = 0`) tie-breaking constraints until an incumbent is found (or throttle them during open SAT searches).
3. **Keep permanent CNF substitutions (`eqLits` / clique cores) pure-hard or reversible:**
   - **Hard-only clique reformulation (already implemented in `e840b68`):** `getSoftLitIncompatibilities()` must use `simplePropagate(false)` so `MaxCDCL`'s clique-core + BVE simplification only groups genuine hard mutexes in $H$.
   - **Guarding `failedLiteralDetection()` dominance `eqLits`:** On `idx=24` (`2,345` `eqLits`) and `idx=471` (`657` `eqLits`), permanently substituting dominance-derived literal equivalences into $H$ makes dominance pruning *irreversible* even if lazy checks are later paused. A clean option is to either (a) allow `encLazyPreProp` in `failedLiteralDetection()` to derive **failed literals (L0 units)** only—or cap/disable dominance-based `eqLits` substitutions—or (b) only enable dominance `eqLits` when proving UNSAT after an incumbent is found, keeping the SAT solution space intact while preserving `idx=11`-style wins.

---

> **Update (`df4fe02`):** Rather than an adaptive relaxation schedule with thresholds, the SAT-witness pruning pathology above was resolved cleanly in unweighted `MaxACDC` via parameter-free **Dual-Role Lazy Dominance** (`-acdc-lazy-on-conflict` + `-acdc-lazy-polish`) together with pure-$H$ `equivLits` guarding (`idx=24`: `fsblEq` `2,413 → 376`, `2,766 s → 1,943 s`, final UNSAT `UB=6` `47.6k → 19.6k` confl). See [paper_dual_role_dominance.md](paper_dual_role_dominance.md) for the full design, `planning-hplus` `>1,000×` primal–dual case study, and 8-way ablation.
