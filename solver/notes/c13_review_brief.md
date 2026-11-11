# Pruning constraints in MaxCDCL's bound computation: what we measure and what is unexplained

A brief for an agent that reads the code and proposes hypotheses. Written on 11 November 2026, on the local branch `solver` (commit 715f5a9 plus the uncommitted work of C13 steps 4 to 7b). Nothing here is pushed.

Tags used below: **[V]** verified on 11 November against the code or the data files; **[N]** taken from our notes (`PLAN.md`, `notes/results.md`, `notes/practical_design_notes.md`, `maxacdc/FORK.md`) and not checked again; **[H]** a hypothesis or an idea, not tested.

## 0. Summary

- MaxACDC is a fork of MaxCDCL 2026 (an exact Max-SAT solver) with *pruning constraints*, one per variable. We compare three ways of giving them to the solver. **A**: the constraints act in the main search only; the bound computation (the lookahead) does not see them. **B**: the whole family of clauses of every constraint is written once as ordinary hard clauses, in place of the check; every routine that reads clauses sees them. **C**: A plus running counters inside the first phase of the lookahead; no clauses are stored.
- Against A, over five instances with 30 seeds each (geometric mean over the instances of the ratios of the medians), the conflicts are 0.75 for B and 0.90 for C; the instructions retired are 1.20 for B and 1.03 for C. B has the smallest search but costs most on the dense instances (1.8 times A's instructions there; 0.91 on the sparse ones). C nets nothing: 10% fewer conflicts, 14% more instructions per conflict.
- By Lemma L (§2.2), the first phase of C is a run of the unchanged lookahead on the database D plus the families, so B minus C should not be inference power in phase 1, if the code meets the lemma (checked at run time, 0 failures). It is reach (the second phase of the lookahead, probing, vivification, the root steps, the soft-literal incompatibilities), the choice of explanations, or effects on the search path. None of these is separated: the fork has no switches for them.
- Two mechanism facts that change how the data must be read (§2.3, §6): 82 to 89% of all conflicts are UB-cuts of the lookahead, and the lookahead's call rate is regulated by its own recent success (a target band of 60 to 75%). The success rate per call does not rise with the constraints (0.69 plain, 0.66 A, 0.66 C, 0.65 B); what falls is the number of calls and UB-cuts per run.
- The user's framing: everything that B writes as clauses is implicitly present in the instance, and we cannot find a way to use it fully; the user is not sure that we are not missing something. The review should find out what, if anything: a part of the solver that could use the information and does not, a loss inside C, or an effect that is not about information at all.

## 1. The question and the framing

The pruning constraint of a variable v says: either the preferred literal ℓ_v is true, or the weight of the true terms is at most a bound b_v. It follows from the instance (the clause weights around v) and it is not a logical consequence of the formula: it is a dominance-breaking constraint, valid because some optimal assignment satisfies all of them (§2.2). Its *family* is the set of clauses that say the same thing in CNF: ℓ_v or the negations of the terms of any minimal set of weight above b_v. Unit propagation over the family and the rules K1 to K3 of §2.2 draw the same inferences.

So the information of a constraint can reach the solver in three ways: through our check (A, main search only), through the written family (B: everything that reads clauses sees it, at a cost that grows with the family), or through counters in one routine (C: cheap, one routine). B shows what the information is worth when every routine sees it; C shows what we get from one routine at a price that does not pay at our instance sizes. The open question is what B gets that C does not, and whether anything in the constraints is still unused by both.

Two readings of "information", to keep them apart: (i) the unit-propagation content of the family, which K1 to K3 compute and B's watched clauses compute; (ii) anything stronger than unit propagation over one constraint at a time, for example reasoning that joins two constraints with shared terms, or a constraint with the cores of the bound computation. Neither B nor C aims at (ii); B gets part of it through routines that probe and resolve on clauses.

## 2. Background needed to read the code

### 2.1 Instances and notation

- The panel (§4) is unweighted Max 2-SAT: only soft clauses of two literals, weight 1 **[V]**: Max-Cut on random regular graphs (each edge as two 2-clauses): `maxcut-reg3_s5` (220 variables, 660 clauses), `maxcut-reg4_s4` and `maxcut-reg4_s7` (130 variables, 520 clauses); `pm1s_80.1`, a Biq Mac ±1 instance (80 variables, 632 clauses); `p2500`, Borchers' random 2-SAT (100 variables, 500 clauses); `gnp-d16_s9` (60 variables, 516 clauses, about 17 clause occurrences per variable). Terms per constraint (median) and the family sizes **[N]** (`PLAN.md`, C14): 3 terms and 660 clauses on reg3, 4 terms and 780 clauses on reg4, 8 terms and 34,060 clauses on pm1s_80.1, 10 terms and 38,028 clauses on p2500 (42,335 with 16 constraints of unequal weights), 17 terms and 40.7 million clauses on gnp-d16_s9.
- Bounds in our notes use the maximization view: UB(node) is an upper bound on the number of clauses any assignment below the node satisfies, LB is the incumbent's score, and a node is pruned when UB ≤ LB. The code minimizes falsified clauses, like most Max-SAT solvers, and swaps the names: its `UB` is the incumbent's cost, and `lb = UB − falseLits.size()` (in `lookahead_`) is the number of further falsified soft literals needed to reach it. A **UB-cut** in our notes is a node cut off because the lookahead shows that its upper bound is not above the incumbent: the successful lookahead of the code (`nbLKsuccess`, printed as `nbSuccLK`).

### 2.2 The constraint, its family, Lemma L

- **[N]** `notes/practical_design_notes.md`, Section 1. For a variable v with preferred literal ℓ_v: C(ℓ_v) reads "ℓ_v = 1, or Σ over true terms t of w_t ≤ b_v". The terms are literals of other variables, with integer weights (equal terms merged, complementary terms cancelled), b_v ≥ 0 an integer. In the form of the paper (Lemma 2.4 for 2-CNF): the branch v = 0 only needs the completions in which v = 0 satisfies strictly more clauses than v = 1, which is C(v): #{(v ∨ D) : D false} + #{(¬v ∨ E) : E true} ≤ d(¬v) − d₁(v) − 1, with d(¬v) the number of clauses containing ¬v and d₁(v) the number of unit clauses (v). By Lemmas 2.4′ and 3.1, some optimal assignment satisfies all constraints (it is *admissible*), so adding them keeps the optimum. Learned clauses of the solver are valid for the *improving* assignments only (those that are admissible and beat the incumbent).
- The **family** of C(ℓ_v): the clauses (ℓ_v ∨ ¬t₁ ∨ … ∨ ¬t_k) over the minimal sets {t₁, …, t_k} of terms of total weight above b_v. With equal weights there are C(|T|, b+1) clauses. Fam(K) is the union over all constraints.
- **Lemma L** (design notes, end of Section 1; the label is a placeholder): in the first phase of the lookahead a constraint may act by three rules. K1: ℓ_v false, the true terms weigh at most b_v, t open, U a minimal set of true terms with w(U) + w_t > b_v: derive ¬t. K2: ℓ_v false and a minimal set U of true terms with w(U) > b_v: conflict. K3: ℓ_v open and such a U: derive ℓ_v. The explanation is the family clause (ℓ_v ∨ ¬U ∨ ¬t) or (ℓ_v ∨ ¬U). Then the lookahead with these rules is a run of the unchanged lookahead on D ∪ Fam(K) with reasons from that database; by assumption (M), taken from MaxCDCL (its lookahead and conflict analysis are correct for any clause database whose clauses every improving assignment satisfies), the groups, UB-cuts, hardened literals and learned clauses are valid, and the solver stays exact. The lemma does not cover the second phase of the lookahead, where the constraints are switched off, nor constraints of eliminated variables.

### 2.3 How MaxCDCL searches and bounds (the parts that matter here)

All in `maxacdc/code/core/Solver.cc` unless stated; line numbers are those of 11 November **[V]**.

- `search()` (5114): decide, `lPropagate()` (4495: unit propagation, the check armed, and the hardening loop), then `lookahead()` (6395: a loop around `lookahead_()` that propagates again if the lookahead produced new facts), then, at a dead end, `analyze` or `analyzeSoftConflict`, learning, backjump. At every dead end (a hard conflict, a bound conflict `softConflictFlag`, or `lookahead()` returning false), `conflicts++` (5283), and `softConflicts++` for a bound conflict (5304). So **#conflicts is the number of dead ends of the search, that is, the leaves of the tree**.
- **The lookahead**, `lookahead_()` (6428 to 6749). Soft clauses are soft literals (`softLits[v]`, one auxiliary variable per soft clause). Phase 1 assumes the free soft literals one at a time (`pickAuxiVar`, `uncheckedEnqueueForLK`), propagates (`propagateForLK`, 5742, its own loop over the shared watch lists), and a contradiction (a conflict clause, or a falsified soft literal `falseVar`) gives a *core*: a group of soft literals that cannot all be satisfied (`allocNewCore`, `lookbackResetTrail`, 5956). Every disjoint core adds one to `nbConfl`. After a contradiction the trail is cut back to `trailRecord`, the node's assignment. Two special contradictions: one with no assumed soft literal in it gives a fix by the lookahead (`fixByLookahead`, 6353: a learned clause from the reasons), and at decision level 0 a unit (`learnIsetClause`, 4634). When `lb == nbConfl + costByLA` the node is cut: a **UB-cut**, `softConflictFlag = true`, `nbLKsuccess++` (6655 to 6675). If phase 1 falls short, **phase 2**, `furtherLookahead` (`FurtherLA.cc` 10; `furtherLookahead3` 187), tries to find the missing cores by re-testing the small cores (2 or 3 soft literals) of phase 1 (`propagateSoftLitForLK`, which calls `propagateForLK(true)`); a UB-cut can also come from phase 2 (6697 to 6713); a shortfall of one hardens literals (a quasi-soft conflict).
- **The lookahead is not called at every node.** A probabilistic gate (`toDo`, 6469 to 6511) decides from the recent success: per (lb, decision level) statistics `Qs[lb][level]` (`q.yes`, `q.no`, updated with `stepSizeLB` after each call), a coefficient `coef` that grows when the overall success rate `mySucc/myLH` exceeds 75% and shrinks below 60%, a threshold `thres` set after failures, and the conditions `restricted`, `earlyExited` and `LOOKAHEAD == nbLKsuccess`. Phase 2 has its own gate (`Q2s`, `coef2`, `nbSuccFurtherLA`). So the success rate per call is a regulated quantity, and a stronger lookahead shows up as more or better-placed calls, not necessarily as a higher rate. `PLAN.md` C13 point 6 already notes it **[N]**: "more UB-cuts mean more calls; this probably explains part of the gaps in C14 step 1 (to check)".
- Measured in our grid **[V]** (geometric mean over the five instances of the per-instance medians): UB-cuts per conflict 0.89 plain, 0.82 A, 0.84 C, 0.85 B; lookahead calls per conflict 1.29, 1.23, 1.27, 1.31; UB-cuts per call 0.69, 0.66, 0.66, 0.65.
- Soft-literal incompatibilities are prepared by `findConflictSoftLits` (7502, with `simplePropagate`) and the root steps of `initialization()`.

### 2.4 Where our constraints enter the code

- Data and check: `pcInit` (9499), `pcCheck` (10240), `pcPropagateLit` (10299), `pcCheckPref` (10321, the direction that forces ℓ_v), `pcNewClause` (10143), `pcWriteFamily` (10109). The check is called from the watch loop of `propagate()` after each literal (3611) only when `pcArmed`, and `pcArmed` is set only inside `lPropagate()` (4501 to 4524) **[V]**. Every other caller of `propagate()` is blind to the constraints. Reasons of the check are temporary clauses (`pcTemp`, never attached), freed when the literal is undone (`pcFreeReasons`, 2819).
- Counters in the lookahead (C): `lkInit`, `lkBegin` (9706, from `LkGuard` in `lookahead_` at 6554), `lkEnd` (9728, called at 6690 before phase 2), `lkPropagateLit` (10044, called from `propagateForLK` at 5873), `lkAct` (9961: the rules K1, K2, K3), `lkCollect` and `lkChoose` (9929, 9939: the explanation), `lkAlloc` (9914), `lkReset`, `lkContradiction`, `lkUbCut`, and the run-time checks `lkCheckExplanation`, `lkCheckCounts`, `lkCheckFixpoint`. Trace writer: `core/AcdcTrace.cc`.
- Switches and counters: `maxacdc/FORK.md`; the stats line `c acdc-fixed {...}` at the end of a run.

## 3. The configurations

### 3.1 What each one is

| label | name in notes and tools | switches | what it does |
|---|---|---|---|
| plain | plain | none | MaxCDCL 2026, no constraints |
| **A** | check | `-acdc-fixed` | The constraints are checked in the main search, in both directions: terms forced false, conflicts, and ℓ_v forced when the true terms exceed the bound. The reasons are temporary clauses used by the conflict analysis. The lookahead does not see the constraints; it sees clauses, among them learned clauses that may carry some constraint reasoning from the analysis. |
| **B** | family, "way (a)" of C14 | `-acdc-fixed -acdc-clauses=1000000` | Every constraint whose family has at most 1,000,000 clauses is written once, at the end of `pcInit()`, as ordinary hard clauses (allocated, pushed to `clauses`, attached, never deleted); our check skips it. On the five panel instances every constraint was written (`pc_checks` is 0 in all 150 runs **[V]**). It is *all* the clauses of the families, not the reasons that a search produces. The step before it, C10 and C12 (`-acdc-keep-reasons`), stored one clause per event as a learned clause of the local tier, and `reduceDB` deleted about half at each clean-up; those are a changing subset of B's clauses. |
| **C** | c13 | `-acdc-fixed -acdc-lookahead` | A, plus counters in the first phase of the lookahead: each constraint keeps a running count of its true terms; when the count passes a threshold the rules K1 to K3 run, and each inference gets an explanation, a minimal set of true terms, earliest on the trail first, written as a temporary clause that the trace-back reads and `lkReset` frees. Nothing is stored. The second phase of the lookahead still does not see the constraints. An inference whose premises were all assigned before the call is skipped (the premise rule: the main check should have drawn it). |

Earlier variants, for the history in §6: `-acdc-one-way` (the first version of the check, which never forced ℓ_v), `-acdc-keep-reasons` (stored reasons, above).

### 3.2 Who sees the constraint

| routine | A | B | C |
|---|---|---|---|
| main propagation, `lPropagate` → `propagate` **[V]** | the check, both directions | the family clauses, by watched literals | as A |
| conflict analysis (`analyze`, `analyzeSoftConflict`) **[V]** | reasons of the check: temporary clauses | reasons are family clauses | as A |
| lookahead, phase 1 (`propagateForLK`) **[V]** | no | yes, clauses on the watch lists | counters and the rules K1 to K3 |
| lookahead, phase 2 (`furtherLookahead`) **[V]** | no | yes | no (`lkEnd()` before it) |
| `simplifyAll`, level 0: failed-literal probing through the plain `propagate()`, vivification of the core and tier-2 learned clauses **[N]** | no | yes, through propagation (the family clauses are original, so they are not vivified themselves) | no |
| soft-literal incompatibilities, `findConflictSoftLits` with `simplePropagate` **[N]** | no | yes | no |
| root steps: MaxCDCL's own preprocessing and elimination, hardening at the root **[N]** | no | yes: the family enters after the elimination of the parsing stage and later steps treat it as original clauses; in C14 step 1 the root fixed 64 of 500 soft clauses on `p2500` and 4 of 632 on `pm1s_80.1`, and none in any other configuration | no |
| elimination that `search()` runs at its simplification points **[N]** | a constraint that mentions an eliminated variable is skipped (`pcGone`) | the family clauses take part in the elimination as original clauses (not checked) | as A |

The plain `propagate()` has callers well beyond these (grep, not classified): Solver.cc 1056 to 1742, 1883, 2090, 2307, 2440, 2470, 2626, 4098, 4135, 4462, 5086, 5142, 5226, 7155, 7782; `EliminateVars.cc` 133, 1676, 1709; `SimpSolver.cc`; `simplePropagate` at Solver.cc 876, 1437, 1464, 7150, 7178 and `EliminateVars.cc` 528, 1566. In A and C none of them checks the constraints; in B all of them see the clauses.

### 3.3 What B and C do not share

1. Reach: phase 1 only in C; everything that reads clauses in B (§3.2).
2. The explanation of an inference. In B it is whichever family clause the watch loop reaches first. In C it is chosen: a minimal set of true terms, earliest on the trail first (`lkCollect` sorts the true terms by `trailIndex`, i.e. `vardata[v].index`; `lkChoose` takes earliest first and then drops the latest ones that are not needed). The explanation decides the group of soft literals of a core, and the bound counts disjoint cores.
3. The premise rule of C skips an inference with no premise assigned in the call, and a conflict of two literals with a fact of the node (`lkAct`, around 10003). In B the lookahead's clause propagation would also make an inference of that kind if one were still open (the main search has normally drawn them already).
4. The path of the search. B adds clauses to the database, which take part in conflict analysis (VSIDS bumps, LBD, clause-database reduction) and in elimination; C and A add no clauses.
5. Cost: B puts its clauses on the watch lists (clauses on a literal's watch list: 3 to 6 on the regular graphs, 223 on Borchers' 2-SAT, 81,295 at degree 16 **[N]**); C pays one count update per constraint that contains the literal set (2 on the 4-regular graphs, 5 on `p2500`, 8 on `gnp-d16_s9` **[N]**).

## 4. What we measure and how

- **Task.** Every configuration solves the same instances to the proven optimum. The panel (C14, plus `gnp-d16_s9`) is the six instances of §2.1; seeds `-rnd-seed=1` to `30`; 690 runs (plain, A, C: 180 each; B: 150, since the families of `gnp-d16_s9` have 40.7 million clauses and cannot be written); all 690 found the optimum **[V]**. Runs take 1 to 100 seconds.
- **Measures.** (1) *Conflicts*: the `c conflicts` line of MaxCDCL, the size of the search (§2.3). (2) *Instructions retired* for the whole run, from `/usr/bin/time -l`: deterministic for a seed, independent of the load of the machine, and it includes the work of the counters; it is the headline cost measure. In this grid the cycles and the user time give the same ratios (over the six instances the geometric mean of A against plain is 0.73 in all three measures; at most 3 points apart per instance; 2.1 to 2.5 instructions per cycle) **[N]**. Counters from the stats lines (`lookaheads`, `successful_lookaheads`, `lk_*`).
- **Statistics.** Ratio of the medians over 30 seeds, with a 95% bootstrap interval of the ratio (not paired); across instances the geometric mean of the ratios (unweighted). One seed cannot be read: the plain fork's conflicts vary by a factor 1.5 to 4.2 over the seeds on one instance (C10 **[N]**); on 11 November a one-seed run suggested more conflicts with the counters, the 30 seeds showed fewer.
- **Frozen binary** `results/raw/c13_grid/maxacdc` (sha 8ea6415539de; all rows record commit 715f5a9, built from the working tree of that day), three runs at a time. Data: `results/c13_grid.csv`; tool: `tools/analysis/c13_grid.py` (`run`, `report`).
- **Limits.** Small instances (60 to 220 variables) fit in the cache and the paper needs hard ones; one size per family, so growth with the size is not measured; unweighted instances only (the fork's scope); the runs shared the machine, so times are noisy (instructions are not).

## 5. Results

Ratios against A (conflicts and instructions retired; geometric mean over the five instances that have all configurations; per-instance numbers in the appendix):

| | conflicts | instructions | instructions per conflict |
|---|---:|---:|---:|
| B (family) against A | 0.75 | 1.20 | 1.60 |
| C (counters) against A | 0.90 | 1.03 | 1.14 |
| C against B | 1.21 | 0.86 | 0.71 |
| A against plain | 0.72 | 0.70 | 0.98 |

(A against plain over all six instances: conflicts 0.76, instructions 0.73.)

By class (geometric means over the instances of the class): sparse = the three Max-Cut graphs (3 or 4 terms per constraint); dense = `pm1s_80.1` and `p2500` (8 to 10 terms).

| | B conflicts | B instructions | C conflicts | C instructions |
|---|---:|---:|---:|---:|
| sparse, against A | 0.84 | 0.91 | 0.93 | 1.05 |
| dense, against A | 0.63 | 1.80 | 0.87 | 0.99 |

What this says, in words:

- The constraints help in the main search (A against plain: 0.72 of the conflicts), on the 4-regular graphs and `p2500` clearly, on `maxcut-reg3_s5`, `pm1s_80.1` and `gnp-d16_s9` not resolvably.
- B has the smallest search on four of the five instances (on `maxcut-reg3_s5` none of the three is below A). It pays in instructions only on the 4-regular graphs, where the family is small (-24% on one, not resolved on the other); on `maxcut-reg3_s5` it loses 9%, and on the dense instances its clauses make every propagation of the lookahead longer (C14 step 1: lookahead work per conflict 16.9 times the plain fork's on `pm1s_80.1`, 3.5 times on `p2500`, in step with the growth of the clause database) and it loses (1.8 times A's instructions).
- C costs about what it saves: 10% fewer conflicts; instructions per conflict up 12 to 16% on five instances (10% on `gnp-d16_s9`); the break-even is a conflict ratio of 1 divided by that price, about 0.86 to 0.89 (the notes say about 0.85); the measured one is 0.90.
- C gets about 40% of B's reduction in conflicts (10 of 25 points); the rest, B against C, is 0.83 of C's conflicts.

## 6. Evidence collected so far

1. **History (the notes have the tables).** C10 (7 Nov): the constraints, with their reasons stored as clauses, cut conflicts on 4-regular Max-Cut to 0.30 to 0.40 of the plain fork's; the pilot's losses were noise; on dense instances a conflict cost 1.30 to 1.35 times as much. C11 (8 Nov): the lookahead is 94 to 98% of the time per conflict; the stored reason clauses (1.94 per conflict on `gnp-d16_s9`) made its propagation scan more. C12 (9 to 10 Nov): reasons only for the analysis removed the slowdown but needed 1.34 to 2.63 times more conflicts; the check had a missing direction (forcing ℓ_v), repaired in step 2; even then the stored clauses added 0.67 to 0.78 of the conflicts on the 4-regular graphs and 0.75 on `p2500`. Since the check is called only in the main search, that remainder can only come from routines that read clauses without calling it: the lookahead (main suspect by frequency), probing in `simplifyAll`, the soft-literal incompatibilities; vivification is hardly a candidate. C14 step 1 (10 Nov): the whole family as permanent clauses reached the kept clauses on the 4-regular graphs (0.94 to 1.13 of them; 0.66 to 0.88 of the new reasons) and went below on `p2500` and `pm1s_80.1`, where the root effect (§3.2) mixes in. C14 step 2: family sizes of 425 of our 560 instances. C13 (11 Nov): the counters in the lookahead, design and Lemma L, steps 1 to 6.
2. **Cuts and calls (§2.3).** The reduction in conflicts is matched by calls and UB-cuts per run: against A, conflicts, lookahead calls and UB-cuts are 0.90, 0.93, 0.93 for C and 0.75, 0.79, 0.77 for B (the plain fork: 1.40, 1.47, 1.52). The success rate per call is flat.
3. **Counters of C (funnel).** The counters of the stats line (`lk_updates`, `lk_checks`, `lk_acts`, `lk_forced`, `lk_conflicts`, `lk_skipped`, `lk_explained`, `lk_binary`, `lk_calls`, `lk_contras`, `lk_contras_used`, `lk_ub_cuts`, `lk_ub_cuts_used`, asserted consistent at each `lkEnd`) show that the code runs. *Used is not necessary*: the UB-cut-level share of "used" is saturated (53 to 99.8%) and the contradiction-level share (6 to 27%) is only an upper bound.
4. **Necessity test (C13 step 7a and 7b).** The solver can write a trace of every contradiction of the lookahead (`-acdc-trace=<file>`), and `tools/analysis/c13_necessity.py` replays it offline with its own unit propagation over the database D and the start database D0 (z3 for the SAT tests, which are parked, step 7c to 7e). Checks passed: the explanations reproduce every contradiction by unit propagation (0 failures among 40,074 to 428,914 contradictions per trace) and unit propagation refutes every unused contradiction tested (0 not refuted among 12,268 to 77,205). By-product: of the groups that *used* a constraint, plain unit propagation over D refutes 28% (reg3_s5), 13% (reg4_s4), 14% (reg4_s7), 7% (pm1s_80.1), 10% (p2500), 9% (gnp-d16_s9), so at least 72 to 93% of the used groups are beyond plain propagation, which is 6 to 24% of all contradictions the lookahead finds. So the constraints do add contradictions beyond propagation, and the success rate per call still does not rise: the new sets do not raise the bound more often **[N]**.
5. **Price of C (profile).** The CPU time per conflict rises by 10 to 23% (`tools/analysis/c13_profile.py`: `reg3_s5` 284 to 322 µs of which 17 are the new code, `reg4_s4` 242 to 298 with 18, `gnp-d16_s9` 321 to 353 with 14; `p2500` too short to sample). The counters, rules and explanations are 5 to 7% of a conflict; more than half of the price is MaxCDCL's own lookahead propagation and trace-back working on the extra inferences. The instructions per lookahead call rise by 8 to 14%, MaxCDCL's own tick count per call by 4% only.
6. **Correctness of C.** Lemma L (proof in the notes, on the assumption (M)); run-time checks (`-acdc-lookahead-check=N`: explanations, running counts against a recount, the fixpoint: no rule applies at the end of a propagation without conflict, except what the premise rule leaves out); the exactness harness `tools/fuzz.py` (1,000 random instances, 16 configurations, seeds 1 and 2, both draws: 0 failures; each optimum is compared with the harness's reference). So the code is believed to meet the lemma; the lemma's coverage is phase 1 only.
7. **An imperfection seen on 11 Nov, not quantified [H].** While writing the run-time check, I found that `vardata[v].index` of some facts of the node is stale (it can exceed the trail size), so the check decides node facts by their level and not by the index. `lkCollect` orders the true terms by that index, and I did not examine in which cases the order is then wrong; if a node fact sorts after a call literal, the explanation uses more call literals, the group of the core is larger, and the bound is weaker. It is sound either way.

## 7. What is open

### 7.1 Observations that need an explanation

1. B 0.75 against C 0.90 of A's conflicts although phase 1 of C is, by Lemma L, the same inference as B's clauses.
2. The success rate per call does not rise, yet the search gets smaller (calls and UB-cuts fall with the conflicts), and 6 to 24% of the contradictions of C need more than plain propagation.
3. Class dependence: B against A is 0.84 on the sparse graphs and 0.63 on the dense ones, C 0.93 and 0.87; on the 3-regular graph nothing is resolvable (A against plain 0.92, B against A 1.02, C against A 1.09); C does nothing on `gnp-d16_s9` (1.00).
4. A root effect with clauses only (`p2500`, `pm1s_80.1`).
5. The price of C is 10 to 23% per conflict and more than half of it is MaxCDCL's own code.

### 7.2 Not measured

- UB-cuts per phase. MaxCDCL already prints the calls and successes of phase 2 (`#FurtherLA`, `#SuccFurtherLA`, `skipLA2`; `Solver.cc` 8939 to 8947 **[V]**), and a success of phase 2 is a UB-cut (`FurtherLA.cc` 69 to 72 and `Solver.cc` 6697 to 6713), so the UB-cuts of phase 2 are `#SuccFurtherLA` and those of phase 1 are `nbSuccLK` minus that. The grid did not record these fields and did not keep the raw outputs, so there are no data for A, B and C. Also not measured: the cores found per phase; the distribution of the decision level of UB-cuts; the calls and their gate decisions.
- Any direct measure of *bound strength* on the same node. All our measures are of whole runs, and a run's path changes with every switch (activities, phases, learned clauses, restarts, random draws, the sequence of solutions). C10 planned a "shadow mode" (the lookahead with and without the constraints on the same path), optional, not built.
- Which routine gives B its reach: the fork has no switch for probing, vivification, the second phase, the incompatibilities or the root; no counters of what each derives (units found by probing, soft clauses fixed at the root, cores of phase 2).
- The number of constraints that are gone (eliminated variables) at the start and during the search, per configuration (`-acdc-dump` prints, per variable, its constraint or why it has none).
- `lk_skipped` (inferences left out by the premise rule) per instance is in the stats line but not in the grid's CSV.
- Growth with the size of the instance, hard instances, weighted instances.

### 7.3 Leads for the reader [H]

Listed so that they can be covered or dismissed; none is tested.

1. **Phase 2.** C stops at `lkEnd()` before `furtherLookahead`, whose propagation (`propagateForLK(true)`) sees the family in B. If phase 2 delivers a good share of the UB-cuts, B's reach is largely this. The Lemma L argument (c) looks the same for phase 2 (a run of the unchanged lookahead on D ∪ Fam), but the resets there are of its own. Test: `#SuccFurtherLA` against `nbSuccLK` in A, B and C (printed already, not recorded by the grid); the cores found in phase 2 would need a counter.
2. **The routines that propagate without the check**: probing, vivification, the soft-literal incompatibilities, the root steps, elimination during search; see the list of call sites in §3.2. Test: counters of what each derives in A, B, C; a switch that hides the family from one routine at a time.
3. **The explanation choice in C** (§3.3 point 2) and the possible stale-index effect (§6 item 7): the size and overlap of the cores in C against B. The bound counts disjoint cores, so smaller or less overlapping groups mean a stronger bound.
4. **Path effects.** A part of B's gain may come from the clauses taking part in the conflict analysis and the clause-database management, not from information; 30 seeds average over the random draws, not over systematic differences. A paired, same-node comparison would separate them.
5. **The gate.** A stronger lookahead is called differently; the gate's tables (`Qs`, `Q2s`) and `coef` react to the success rate. Test: log the gate decisions per (lb, level); compare the call pattern of A, B, C at the same nodes.
6. **The premise rule and the filters of C**: skipped inferences (`lk_skipped`), the threshold `lkThr` (sound: a count below the threshold cannot make a rule applicable), the skip of a conflict of two literals with a node fact (`lkAct`). If many inferences are skipped on an instance, B would make them inside the lookahead.
7. **Beyond unit propagation (§1, reading (ii)).** Nothing in A, B or C reasons with two constraints at once or joins a constraint with the cores. Whether such reasoning exists in a form that is cheap, and whether it adds anything, is open.
8. **Ways to give every routine the constraint without writing the family** (from `PLAN.md`, C14): (a) the family as clauses (B, done); (b) a counter in CNF (auxiliary variables "at least j of the first i terms are true", about |T|·(b+1) variables per constraint and twice as many clauses of two or three literals; MaxCDCL does this for its own cardinality bound in `core/Sinz.cc`, disabled above 200 soft clauses; parked on 9 Nov; risks: the lookahead propagates the counter variables, the analysis learns clauses over them, MaxCDCL may branch on them); (c) our own structure called from every routine that propagates (main search done, the lookahead C13 done for phase 1, vivification and probing not done); (d) a sample of the family as clauses (C15, open). The reasoning behind the choice of representation is in C14 of the plan.

## 8. Where things are

- Code: `solver/maxacdc/code/core/Solver.cc`, `Solver.h`, `FurtherLA.cc`, `AcdcTrace.cc`; `simp/Main.cc` (the options). The binary: `solver/maxacdc/code/simp/maxacdc` (built with `make` in `simp/`). Run: `maxacdc <instance.wcnf> -acdc-fixed [-acdc-lookahead | -acdc-clauses=1000000] -rnd-seed=N`; the stats lines are at the end of the output (`c conflicts`, `c nbLK: ... nbSuccLK: ...`, `c acdc-fixed {...}`).
- Notes: `solver/notes/results.md` (sections C10, C11, C12, C14 steps 1 and 2, C13 step 6), `solver/notes/practical_design_notes.md` (Section 1: the constraints and Lemma L), `solver/PLAN.md` (part 2: tickets C01 to C15; C13 and C14 are the relevant ones), `solver/maxacdc/FORK.md` (switches and counters).
- Data: `solver/results/c13_grid.csv` (columns: instance, config, seed, status, instructions, cycles, conflicts, decisions, propagations, ticks, lk_ticks, lookaheads, successful_lookaheads, pc_checks, pc_forced, pc_conflicts, lk_*, commit, binary_sha); `results/c14_clauses.csv`, `c12_*.csv`, `c10_seeds.csv`. Instance paths: `INSTANCES` in `tools/analysis/c13_grid.py`.
- Tools (`solver/tools/`, README there): `analysis/c13_grid.py`, `c13_trace.py`, `c13_necessity.py`, `c13_profile.py`, `fuzz.py` (the exactness harness, configurations in `fuzz_configs_maxacdc.txt`), `gen.py` (instance generators); tests: `python3 -m unittest discover -s tools/tests` from `solver/` (75 tests).

## 9. Ground rules and what we would like back

- Read-only: do not change the code, the notes or the data; do not commit or push (the repository is public, the branch `solver` is local and stays so).
- Do not run experiments beyond a few seconds. Propose them with the instances, seeds, measures and the machine time they need; the user decides.
- Mark every claim as verified (give the file and line, or the data) or as a hypothesis.
- Answer in plain words, conclusion first, no per-instance tables unless asked, and one open question at a time to the user.
- Hypotheses wanted: each with (1) the claim, (2) the evidence for and against from the code and from the data we already have, (3) what it predicts that its alternatives do not, (4) the cheapest test, preferring existing counters and the CSV, then a counter, then a switch. Rank them by how much of the B-minus-C gap they could explain. Also report anything in the code that looks like a defect or a deviation from Lemma L, and the places in this brief that you could not follow.

## Appendix: per-instance data

Conflicts, medians over 30 seeds [V]:

| instance | plain | A | C | B |
|---|---:|---:|---:|---:|
| maxcut-reg3_s5 | 50,188 | 46,036 | 50,210 | 46,984 |
| maxcut-reg4_s4 | 37,996 | 24,562 | 19,767 | 16,976 |
| maxcut-reg4_s7 | 89,095 | 45,289 | 41,262 | 37,643 |
| pm1s_80.1 | 6,940 | 6,714 | 6,160 | 5,315 |
| p2500 | 12,089 | 7,806 | 6,434 | 3,890 |
| gnp-d16_s9 | 8,958 | 9,282 | 9,324 | not run |

Conflicts against A (ratio of medians; * where the 95% interval of the ratio excludes 1):

| instance | C | B |
|---|---:|---:|
| maxcut-reg3_s5 | 1.09 | 1.02 |
| maxcut-reg4_s4 | 0.80* | 0.69* |
| maxcut-reg4_s7 | 0.91 | 0.83* |
| pm1s_80.1 | 0.92 | 0.79* |
| p2500 | 0.82* | 0.50* |
| gnp-d16_s9 | 1.00 | not run |

Instructions retired, billions, medians [N, `notes/results.md` C13 step 6; ratios from the data]:

| instance | plain | A | C | B | C against A | B against A |
|---|---:|---:|---:|---:|---:|---:|
| maxcut-reg3_s5 | 97.2 | 89.6 | 113.8 | 97.4 | 1.27 | 1.09 |
| maxcut-reg4_s4 | 72.1 | 46.7 | 42.4 | 35.3 | 0.91 | 0.76 |
| maxcut-reg4_s7 | 197.3 | 102.4 | 104.3 | 94.0 | 1.02 | 0.92 |
| pm1s_80.1 | 26.9 | 29.0 | 29.1 | 62.2 | 1.00 | 2.15 |
| p2500 | 19.6 | 9.9 | 9.6 | 14.8 | 0.98 | 1.51 |
| gnp-d16_s9 | 28.2 | 25.0 | 28.3 | not run | 1.13 | not run |

UB-cuts per conflict / lookahead calls per conflict (medians) [V]:

| instance | plain | A | C | B |
|---|---:|---:|---:|---:|
| maxcut-reg3_s5 | 0.86 / 1.24 | 0.82 / 1.20 | 0.83 / 1.20 | 0.83 / 1.20 |
| maxcut-reg4_s4 | 0.87 / 1.25 | 0.83 / 1.26 | 0.87 / 1.29 | 0.89 / 1.31 |
| maxcut-reg4_s7 | 0.88 / 1.25 | 0.85 / 1.33 | 0.87 / 1.33 | 0.88 / 1.35 |
| pm1s_80.1 | 0.93 / 1.39 | 0.91 / 1.35 | 0.92 / 1.38 | 0.93 / 1.41 |
| p2500 | 0.93 / 1.35 | 0.69 / 1.06 | 0.72 / 1.19 | 0.73 / 1.27 |
| gnp-d16_s9 | 0.93 / 1.45 | 0.80 / 1.25 | 0.78 / 1.31 | not run |
