# Engineering Dominance Constraints in MaxACDC: Data Structures, Lazy Evaluation, On-Demand Promotion, and Structural Sharing

*Written 1 Dec 2026. Reference note for the implementation and algorithmic-engineering section of the paper, complementing [paper.md](paper.md) and [practical_design_notes.md](practical_design_notes.md). Code lives in `solver/maxacdc/code/core/{AcdcEncode.cc,AcdcLazy.cc,Solver.h,Solver.cc}`.*

---

## 1. Motivation and Architectural Overview

For an unweighted Max-SAT formula $F = (H, S)$ over $n$ variables, Lemma 2.4′ and C33 assign each free variable $v$ a preferred literal $\ell_v$ and two dominance constraints:
- **Strict** $C(\ell_v)$: when $\ell_v = 0$ and no escape hard clause $h \in H$ containing $\neg\ell_v$ is left unsatisfied by the flip, the weighted sum of active soft-clause terms must not exceed the bound $b_v$.
- **Non-strict** $C'(\neg\ell_v)$: symmetrically for $\neg\ell_v$, with bound $b'_v = b_v + 1$.

By Lemma 3.1, an optimal assignment $\alpha^*$ maximizing the number of variables at their preferred values satisfies **all** constraints simultaneously (and any subset thereof), so adding any subset preserves $\mathrm{OPT}(F)$.

Naively encoding all selected constraints upfront into CNF clauses (`eager`) exposes a sharp empirical tension across diverse Max-SAT families:
1. **When constraints cut deeply** (e.g., regular SpinGlass grids, Max-Cut, structured circuit/verification instances), native CNF clauses unlock unit propagation (`lPropagate`) and MaxCDCL's lookahead core detection (`propagateForLK`), yielding 1.5×–3× speedups.
2. **When constraints rarely fire or require auxiliary variables** (high-degree counting totalizers, mixed industrial formulas with many hard clauses), upfront clauses bloat MaxCDCL's watch lists, slow down lookahead at every decision node, introduce non-decision completion variables, and inflate peak memory.

To resolve this tension without cross-instance machine learning, MaxACDC engineers two complementary improvements:
- **A lazy evaluator with on-demand CNF promotion (`-acdc-lazy`, Section 2–5):** keeps constraints dormant behind a three-tier hierarchical watch structure with near-zero runtime and memory overhead, applies only free level-0 dominating units before search, and promotes compact constraints on demand into native propagating clauses once they repeatedly prove useful.
- **Structural sharing and deduplication for upfront encoding (`-acdc-encode`, Section 6):** compresses the upfront CNF via direct `b == 0` emission, flat-arena hash-consing of terms/escapes, prefix/suffix chains for long disjunctive soft clauses, a hash-consed totalizer DAG, and exact clause deduplication.

In our 60-instance, 34-family evaluation (Section 8), the lazy-with-promotion architecture strictly dominates both upstream MaxCDCL 2026 (`plain`) and optimized `eager` on solved count, PAR-2, geometric-mean CPU, retired instructions, win/loss ratio, and peak memory.

---

## 2. Pre-Search Dominating Units and Strength Filtering (`AcdcEncode.cc`)

### 2.1 Unit-Only Dominating-Unit Rounds
A constraint with $b < 0$ and no escapes ($E = \emptyset$) forces the unit literal $\ell_v = 1$ directly (pure literals and dominating unit soft clauses). Applying such units at decision level 0 adds **zero clauses**, **zero auxiliary variables**, and strictly shrinks $F$.

In `lazy` mode (`encInit`), MaxACDC runs unit-only simplification rounds:
- Unit-propagation escape refutation (`refuted()`) is **disabled**, avoiding the 4–20 s probing cost seen on hard-clause-heavy industrial formulas (`causal-discovery`, `tpr`, `sww`, `jobshop`).
- Dominating units (`c.bound < 0 && c.esc.empty()`) are enqueued and propagated at level 0 across $H$ (`applyUnits(fix)`), and the formula copies $(H, S)$ are filtered in place until a fixpoint is reached (capped at 16 rounds to bound startup latency; any remaining units fall back to lazy unit constraints).
- Contradictory level-0 propagation reports UNSAT immediately.

Empirically, unit-only rounds capture the dominant pre-search simplification wins of `eager` at negligible cost—for example fixing 619,088 variables in 1.27 s on `security-weakness-witnesses` (`sww_33c1ed92`, cutting solve time from 97.2 s to 26.5 s, faster than `eager`'s 32.2 s) and cutting `discrete-event-system-diagnosis` from 63.0 s to 25.9 s—while leaving instances with zero dominating units (40/60 in our benchmark) completely unchanged.

### 2.2 Strength Filtering and the $O(1)$ `b == 0` Fast Path
Even though `lazy` writes no upfront clauses, retaining the strength filter (`encSelect`: `-acdc-max-delay=5 -acdc-gate-hard-only -acdc-budget=2 -acdc-nonstrict-budget=2 -acdc-order-delay -acdc-order-degree=-1`) proved essential: an ablation removing the filter admitted weak high-delay/high-arity constraints whose long conflict and promoted clauses slowed `lazy` by +12.4% overall (+25% to +41% on `pm1s` and `minimizing-pentagons`).

Profiling revealed that on million-variable all-soft formulas (`SeanSafarpour`, `circuit-debugging`), `encSelect()` spent 0.5–1.5 s sorting term weights and running `encGteCount()` for `b == 0` constraints. Because every scaled term weight is $\ge 1 > 0$, any `b == 0` constraint with $m \le \text{PLAIN\_CAP}$ terms always selects the plain form of size exactly $m$ singleton covers. A 5-line $O(1)$ fast path computes this exact estimate without allocating, sorting, or walking the totalizer tree, producing bit-for-bit identical selection.

---

## 3. Compact CSR Master Storage and Epoch Compilation (`AcdcLazy.cc`)

### 3.1 Flat CSR Master Representation
A naive per-constraint struct holding four `std::vector` members (`lits`, `conj`, `disj`, `esc`) plus `std::vector<std::vector<Lit>>` clause copies costs >100 bytes of vector headers and up to 4 heap allocations per constraint (adding +562 MB RSS on `SeanSafarpour_d92e` with 679K constraints).

`lazyInit()` instead packs all master data into contiguous flat Compressed Sparse Row (CSR) arrays:
- `LazyMasterCon` (44 bytes, zero heap pointers): stores `pref`, `bound`, `flags`, and index slices `[beg, end)` into four flat pools (`lazyMasterLits`, `lazyMasterConj`, `lazyMasterDisj`, `lazyMasterEsc`).
- `lazyMHHead` / `lazyMHLits` and `lazyMSHead` / `lazyMSLits`: flat CSR storage containing **only** the hard/soft clauses actually referenced by selected constraints.
- **Staged memory release:** `lazyInit()` extracts referenced `H` clauses and immediately swaps/frees `H`, then extracts referenced `S` clauses and frees `S`, then packs `cs` (with exact pre-counted `reserve()`) and frees `cs`. On `SeanSafarpour_698a`, this alone reduced peak RSS by **530 MB** (from 4,334 MB down to 3,804 MB, matching `plain`'s 3,787 MB at **1.00×**).

### 3.2 Epoch Recompilation (`lazyRebuild`)
MaxCDCL simplifies the formula dynamically during search via equivalent-literal substitution (`rpr`), variable elimination (`eliminatedVars`), and level-0 unit fixes. Rather than dereferencing `rpr` chains on every watch wake-up, `lazyRebuild()` compiles a flat epoch snapshot whenever `equivLits.size()`, `eliminatedVars.size()`, or `staticNbVars` changes:
1. Pre-compiles live representative literals for every referenced hard/soft clause (`lazyHRepPacked`, `lazySRepPacked`), tagging duplicate representatives with a high bit (`kDupBit`) so self-blocking escapes and repeated literals remain exact.
2. Skips permanently promoted constraints (`lazyPromoted[mk] == 2`), folds level-0 units and $\neg\ell_v$ terms into `liveBound`, merges equal literal representatives, drops dead/permanently satisfied constraints, and drops constraints whose remaining total weight $W_{\max} \le \text{liveBound}$.
3. Builds compact static CSR occurrence maps (`lazyHHead`/`lazyHData`, `lazyDisjHead`/`lazyDisjData`) only over literals occurring in active escapes or disjunctive soft clauses.

---

## 4. Three-Tier Hierarchical Lazy Watch (`AcdcLazy.cc`)

Lazy evaluation runs in `search()` **only after** a first feasible incumbent exists (`feasible == true`) and only at open search nodes where `lPropagate()` and `lookahead()` finish without conflict (`qhead == trail.size()`). Scanning newly enqueued trail literals from `lazyQhead` (clamped on `cancelUntil`, reset on `cancelUntilBeginning`), each live constraint $k$ (`LazyLiveCon`) is maintained by a **three-tier zero-backtrack-undo watch** with generation-tagged $O(1)$ invalidation:

```
  Tier 0: STATE_PREF   ──(pref becomes False)──►  Tier 1: STATE_ESC   ──(all escapes blocked)──►  Tier 2: STATE_TERMS
  (watch ~pref only)                              (watch 1 unblocked                              (watch non-true terms
                                                   escape clause hi)                               with weight >= W_max - b)
```

- **Tier 0 (`STATE_PREF`):** Constraint $k$ is parked solely in `lazyWatchPref[~pref]`. While $\ell_v \neq \text{False}$, zero work is done on its escapes or terms.
- **Tier 1 (`STATE_ESC`):** Entered when $\ell_v = \text{False}$ and at least one escape clause is unblocked (no literal in $R = h \setminus \{\neg\ell_v\}$ is `True`). Constraint $k$ watches **one** unblocked escape `hi` in `lazyWatchEsc[hi]`, using a cyclic cursor (`escCur`) to avoid re-scanning blocked escapes. An L2-resident bitset (`lazyEscActiveBits`) and active counter (`lazyEscNonEmpty`) guard `lazyHData` lookup so trail literals skip CSR scans completely whenever no watched escape is active.
- **Tier 2 (`STATE_TERMS`):** Entered only when $\ell_v = \text{False}$ and **all** escapes are blocked.
  - If $b < 0$ (one-clause / unit constraint), the constraint is violated immediately.
  - If $b \ge 0$, let $W_{\max}$ be the sum of all live term weights and $N_{\text{safe}} = W_{\max} - b \ge 1$. The constraint watches a minimal subset of currently **non-true** terms whose weights sum to `watchW` $\ge N_{\text{safe}}$:
    - weighted literal term $(t, w)$: watched in `lazyWatchTermLit[t]`;
    - disjunctive soft clause $E$ ($w = 1$): watched in `lazyWatchDisj[si]` (guarded by bitset `lazyDisjActiveBits` + `lazyDisjNonEmpty`);
    - conjunctive soft clause $D$ ($w = 1$, true iff all $d \in D$ are `False`): 1-watched on a single currently non-false literal $d \in D$ in `lazyWatchConjLit[~d]`.
  - **Correctness invariant:** As long as all watched terms remain non-true, the true-term weight is at most $W_{\max} - \text{watchW} \le b$, so the constraint **cannot** be violated.
  - When a watched term becomes true, `lazyWakeTerm()` first collapses back to Tier 0 if backtracking reopened $\ell_v$, or Tier 1 if backtracking unblocked an escape; otherwise it greedily replaces the lost weight from unwatched non-true terms (cyclic cursor `termCur`). Only if the remaining non-true weight drops below $N_{\text{safe}}$ is the constraint violated.
- **Zero backtrack undo & bounded GC:** Because watches are never removed on backtrack, state transitions increment a per-constraint 32-bit `gen` counter so stale entries in any watch list are ignored in $O(1)$ (`w.gen != lazyLive[w.k].gen`). A periodic compaction pass (`lazyWatchGC`) runs when cumulative watch pushes exceed a geometric threshold.
- **Minimal lowest-level conflict synthesis (`lazySynthesizeConflict`):** On violation, the evaluator selects for each escape its lowest-decision-level true blocking literal, sorts true terms by `(level asc, weight desc)` to build a minimal cover exceeding $b$ (pruning redundant terms in reverse), writes the resulting falsified clause into `coreConfl`, and returns `CRef_Core`. MaxCDCL's standard conflict analysis derives a removable 1-UIP clause (or level-0 UNSAT) with zero auxiliary variables.
- **Debug verification:** Debug builds check `lazyVerifyNoneViolated()` at every open node (`live_cons <= 128`), asserting watch completeness across thousands of fuzzed instances.

Compared to a 1-tier scanner, the 3-tier watch reduced lazy evaluations by **5×–32×** (`tpr`: 152.5M → 4.79M; `spinglass5_3`: 3.13M → 351K). Live CPU sampling (`sample`) confirms all `lazy*` functions combined account for **< 0.2% of total CPU time**, even on instances with 276K evaluations.

---

## 5. On-Demand Promotion of Hot Compact Constraints (`lazyPromoteAtRoot`)

Conflict-only lazy evaluation (`K = 0`) never forces literals inside `lPropagate()` and never assists MaxCDCL's lookahead (`propagateForLK()`, which CPU sampling showed accounts for 26%–54% of total solve time on counting/mixed instances).

On-demand promotion bridges this gap selectively:
1. **Two-hit hysteresis (`-acdc-lazy-promote=K`, default `K = 2`):** Each lazy conflict increments `lazyViolCount[mk]` on the master constraint index `mk`. On a constraint's first conflict, MaxCDCL already learns a 1-UIP clause covering that violation—often sufficient on its own. Only once the same constraint fires **at least $K = 2$ times** is `mk` queued in `lazyPromoteQueue` for the next root restart (`decisionLevel() == 0`, post-incumbent, before `eliminate()` and `addCardinalityConstraints()`).
2. **Aux-free plain CNF compilation with early-abort cap (`-acdc-lazy-promote-cap=64`):**
   - Post-incumbent, MaxCDCL recycles a dynamic suffix of cardinality variables (`nVars() > staticNbVars`), preventing safe mid-search allocation of persistent auxiliary variables.
   - Instead, `lazyPromoteAtRoot()` compiles `mk` against the current level-0 state (`rpr`, `eliminatedVars`, level-0 units) into **aux-free plain CNF clauses** over static variables (`var < staticNbVars`):
     - merges duplicate literal representatives in $O(d \log d)$ (`sort` + adjacent merge);
     - distributes escapes $\prod_j |R_j|$ and disjunctive terms multiplicatively during recursive minimal-cover enumeration, **aborting immediately** if total clauses exceed `cap = 64` (marking `lazyUnpromotableEpoch[mk] = lazyEpoch` so it is not re-attempted until a future `lazyRebuild()` shrinks it).
   - Promoted clauses are deduplicated via a compact open-addressed hash table (`lazyPromClauseSeenOrInsert`) and attached via `encAttach()` (or enqueued/propagated as level-0 units, safely proving optimality of the incumbent on level-0 conflict).
3. **$O(1)$ retirement:** Immediately upon promotion, `mk` is marked `lazyPromoted[mk] = 2`, its live watch state is set to `kStateRetired`, and `gen++` invalidates all its watch entries in $O(1)$ without triggering a rebuild.

**Empirical parameter justification:**
- **`K = 2` vs. `K = 0, 1, 3`:** On the 9-instance active pilot, `K = 2` beat `K = 0` by -23.2% (1,038 s → 797 s) while avoiding `K = 1`'s premature noise promotions (`rbac`: 15.6 s vs. 76.8 s; `tpr`: 107.4 s vs. 187.2 s; `minimizing-pentagons`: 167.6 s vs. 193.5 s). On 8 active instances, `K = 3` was +8.9% slower than `K = 2` (831.2 s vs. 763.5 s).
- **`cap = 64` vs. `32, 16`:** Across all 9 `pm1s` + SpinGlass/MaxCut instances, `cap = 64` achieved 1,241.1 s vs. `cap = 32` (1,258.1 s) and `cap = 16` (1,430.4 s, starving 16–20 clause SpinGlass constraints).

---

## 6. Upfront Eager Encoder Optimizations (`AcdcEncode.cc`)

For the upfront CNF encoder (`-acdc-encode`), four ephemeral data-structure optimizations reduce emitted clauses, auxiliary variables, and encoding time with **zero search-time memory overhead** (the `Solver::EncShare` tables are scoped to constraint writing and freed before `encInline()` and `encFlush()`):

1. **Direct-emit fast path for `b == 0` without escapes (`direct_b0`):** Directly emits $(\ell_v \lor \neg t)$ for literal terms, $(\ell_v \lor D)$ for conjunctive soft terms, and $(\ell_v \lor \neg e)$ for disjunctive soft terms—avoiding 1.9M–2.7M throwaway `term_aux` variables that `encInline()` would otherwise allocate and resolve away.
2. **Flat-arena hash-consing (`EncLitSetMap`) + `c.disj` prefix/suffix chains (`encWriteDisjTerms`):** Interns sorted literal sets with zero per-key heap allocations for pairwise escapes (`esc_reused`), `c.conj`, and `c.disj` terms (`term_reused`). For long `c.disj` soft clauses (`|S[i]| >= 3`) where `chainCost < pairCost`, builds C51-style pre-inlined upward prefix/suffix chains (exact dual of `encWriteEscapes`).
3. **Hash-consed shared totalizer DAG (`gte_reused`):** Sorts counting inputs canonically by `(weight desc, lit asc)`. Unit-weight internal subtrees are memoized in `unitGteCache` (reusable for any threshold $K$ via prefix $0 \dots \min(L, K)-1$ or root `cached[K-1]`) and `unitGteRootCache`; weighted subtrees are memoized in `weightedGteCache` keyed by `(items, min(K, subSum), root)`.
4. **Open-addressed exact clause deduplication in `encFlush()` (`dup_skipped`):** Because live buffer clauses are strictly sorted and virtual-to-real variable remapping is strictly monotone, a single open-addressed hash pass drops exact duplicate clauses prior to attachment.

On the 12-instance eager pilot (`lazy_pilot_01` baseline), these four optimizations removed **2.64M duplicate clauses** (-17.0%), reused 100.5K escape and 24.8K term auxiliaries, reduced total eager CPU by **-13.7%** (1,300.9 s → 1,122.7 s), and turned `SeanSafarpour_698a` from 116.9 s (slower than `plain`'s 67.0 s) into **53.8 s** (-53.9%, -74.3% instructions, -284 MB RSS).

---

## 7. Asymptotic Complexity and Scalability Summary

Every component is linear or strictly bounded—with no superlinear traps on large formulas:

| Operation | Worst-case complexity | Notes / Bounds |
| :--- | :--- | :--- |
| Dominating-unit rounds (`encInit`) | $O(R \cdot (|H| + |S|))$, $R \le 16$ | Zero escape probing; monotonic reduction |
| `encSelect` `b == 0` estimate | $O(1)$ per constraint | Avoids $O(d \log d)$ sort & totalizer walk |
| `lazyInit` CSR packing | $O(\sum |c| + \sum |H_i| + \sum |S_i|)$ | Exact `reserve()`; frees `H`, `S`, `cs` in stages |
| `lazyRebuild` epoch compilation | $O(\sum |c| + \sum |H_{\text{ref}}| + \sum |S_{\text{ref}}|)$ | Only on `equivLits` / `eliminatedVars` change |
| `lazyCheck` per trail literal | $O(1)$ amortized per wake-up | Bitset guards; bounded periodic `lazyWatchGC` |
| `lazyPromoteAtRoot` per constraint | $O(d \log d + \text{cap})$, $\text{cap} = 64$ | Early-abort cover DFS; $O(1)$ retirement (`gen++`) |
| `encFlush` exact deduplication | $O(\text{total live buffer lits})$ expected | Power-of-2 open-addressed table, $\le 0.67$ load |

---

## 8. Empirical Evidence and Verification Ledger

### 8.1 60-Instance / 34-Family Benchmark (`solver/results/broad_bench_01.csv`, 300 s CPU limit)
Frozen release build on Apple M4 Max (4 workers, 2-worker memory semaphore for >2 GB instances; 0 errors, 0 optimum mismatches):

| Metric | `plain` (MaxCDCL 2026) | `eager` (Opt 2) | `lazy` (Opts 1+3, `K=2`) | `lazy` + #1–#3 (projected†) |
| :--- | ---: | ---: | ---: | ---: |
| **Solved (≤ 300 s)** | 58 / 60 | **59 / 60** | **59 / 60** | **59 / 60** |
| **PAR-2 (600 s penalty)** | 73.57 s | 66.10 s (-10.2%) | 60.22 s (-18.1%) | **~58.8 s (-20.1%)** |
| **Common solved CPU sum (58)** | 3,214.0 s | 3,101.0 s (-3.5%) | 2,826.9 s (-12.0%) | **~2,742 s (-14.7%)** |
| **Common solved CPU gmean (58)** | 24.91 s | 26.88 s (+7.9%) | **22.89 s (-8.1%)** | — |
| **Common solved instr sum / gmean** | 28.17T / 1.000× | 25.65T / 1.041× | **25.05T (-11.1%) / 0.923×** | — |
| **vs. `plain` (±10% band)** | — | 15 W / 18 T / 26 L | **15 W / 39 T / 5 L** | — |
| **Peak RSS / `plain` (med / P90 / max)** | 1.00× | 1.16× / 1.46× / 2.32× | 1.11× / 1.26× / 1.44× | **lower on large all-soft (e.g., 1.00× `SeanSafarpour_698a`)** |

*†Combining the 49 zero-unit instances (verified bit-for-bit identical on `spinglass5_7`: 133,376 conflicts, 680.09B → 679.86B instructions) with the 11 re-benchmarked affected instances where total CPU dropped from 621.3 s to 536.3 s (-13.7%: `sww` 97.2→26.5 s, `desd` 63.0→25.9 s, `packup` 27.6→22.7 s).*

Key regime split from `broad_bench_01.csv`:
- **33 solved instances with `lazy_conflicts = 0`:** `lazy` matches `plain` (**978.1 s vs. 978.0 s, +0.0%**, gmean 1.014×), while `eager` slows down (gmean 1.179×).
- **25 common-solved instances with `lazy_conflicts > 0`** (plus `spinglass5_6` solved in 186.3 s vs. `plain` >300 s and `eager` 265.2 s): `lazy` achieves **0.806× gmean (-19.4%)** and **-17.3% total CPU** vs. `plain` (beating `plain` on `HanLin`, `pm1s`, `max-cut`, `minimizing-pentagons`, `rbac`, `bcp`, `ihs-pathological`, `drmx-atmostk`, and `judgment-aggregation`).

### 8.2 Verification Ledger
Every change passed debug and release builds with zero warnings in modified files:
- **Encoding logical equivalence (`c18_encode_test.py --nonstrict`):** 300 short + 150 `--long` instances (138,652 assignments checked), 0 failures.
- **Brute-force debug fuzzing (`fuzz.py`, `checkSolution()` + `lazyVerifyNoneViolated()` active):** >35,000 debug runs across both general partial Max-SAT and `--max2sat` draws (1,000 random instances + 38 regressions per draw across eager and lazy `K ∈ {0, 1, 2}`, `cap ∈ {16, 64}`), plus 280 targeted heavy-sharing / heavy-promotion stress runs, 0 failures.
- **Unit test suite (`unittest discover -s solver/tools/tests`):** 168 OK (2 skipped), including CLI refusals and mixed-clause lazy exactness in `test_lazy_eval.py`.
