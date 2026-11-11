# MaxACDC: the fork of MaxCDCL 2026

MaxACDC (Max-SAT with Accumulating Comparison-Driven Constraints) adds the pruning constraints to MaxCDCL 2026; the plan is part 2 of `../PLAN.md`. This folder starts as an unchanged copy of the unweighted MaxCDCL 2026. `README.md` and `code/LICENSE` are the originals: MIT, © 2022 Jordi Coll, Shuolin Li and Chu Min Li.

## Origin

`solver-MaxCDCL2026.zip` of the MaxSAT Evaluation 2026, Zenodo record [21358014](https://doi.org/10.5281/zenodo.21358014), downloaded on 2026-11-05. Its checksums are in `../external/README.md`, and the archive itself is in `../external/maxcdcl-2026/`.

- Copied: `README.md`, `.clang-format`, `.gitignore`, and `code/` without `code/deps/`.
- Left out, and still in `../external/maxcdcl-2026/`:
  - `bin/`: Linux binaries and the evaluation's run scripts;
  - `code/deps/`: the SCIP 9.2.4 tarball, 17.6 MB;
  - `debug/`: test instances;
  - `doc/`: the solver description, `MaxCDCL2026.pdf`;
  - `tools/`: build scripts that expect the original layout and a clean git tree;
  - `.vscode/`.

## Changes against MaxCDCL 2026

- `code/simp/Makefile`: the binary is `maxacdc` instead of `maxcdcl`.
- File permissions: the archive marks every file as executable; here they are 644.
- The switches of MaxACDC are named `-acdc-<something>` (decided 7 Nov). The first two were named `-c04-count` and `-c04-fixed` until then.
- The switch `-acdc-count` (C04, step 1). At each bound conflict, it counts the refuted literal ℓ and the constraint C(ℓ) it would give, evaluated right after the backjump, and prints one line `c acdc-count {...}` at the end, also at SIGTERM (`c c04 {...}` until 7 Nov). The search is unchanged: with and without the switch, the improving solutions and the conflict counts are identical. The code is marked "MaxACDC" in `core/Solver.h`, `core/Solver.cc` (the end of the file, and two places in `search()` and `addHardClausesForSoftClauses()`) and `simp/Main.cc`.
- The switch `-acdc-fixed` (C04, step 2, first version): the pruning constraints of the fixed orientation (`../PLAN.md`, part 2).
  - Each variable that occurs in no hard clause and in no soft clause of more than two literals gets one constraint C(ℓ_v). ℓ_v is the paper's preferred literal, by the sign of the effective gap. Equal terms are merged into weights, and complementary terms cancel.
  - Only the main search's propagation (`lPropagate`) checks the constraints: a constraint is checked when ℓ_v becomes false and when one of its terms becomes true. A check recounts the true terms, because other routines assign and undo literals on the trail without `cancelUntil`. It forces the open terms whose weight exceeds the slack, or returns a conflict clause.
  - Since C12 step 2 (9 Nov), the check works in both directions.
    - When a term becomes true while ℓ_v is open, `pcCheckPref` recounts the true terms. If their weight exceeds the bound, it forces ℓ_v.
    - Its reason is ℓ_v and the negations of true terms, taken by increasing level until their weight exceeds the bound.
    - The first version checked a constraint only once ℓ_v was false and never forced ℓ_v. The switch `-acdc-one-way` (with `-acdc-fixed`) keeps that behaviour for the comparison. With `-acdc-keep-reasons -acdc-one-way`, the search is that of commit caf2539.
    - `checks_pref` and `forced_pref` in the `c acdc-fixed` line count these checks and the literals ℓ_v they force.
  - A variable already assigned at level 0 when the constraints are built gets no constraint either: MaxCDCL may have removed, as satisfied, a hard clause that blocks its flip. The exactness harness found this case (7 Nov): with x₅ = 0 forced by two hard clauses that were already removed, C(x₅) excluded the optimum.
  - The clauses are reduced by the level-0 literals before the constraints are built: a satisfied clause drops out, false and repeated literals are removed, and a tautology drops out. MaxCDCL keeps some clauses only partly reduced at that point, so without this the gaps and terms depended on the order in which it read the clauses (found by the recomputation of C04, step 3, on 7 Nov).
  - Reason and conflict clauses are created at once, but only for the conflict analysis (C12, 9 Nov). Until then they were kept as learned clauses of the local tier, as MaxCDCL's cardinality reasoning keeps its own, and the lookahead's propagation had to scan them (C11).
    - They are non-learned, never attached to the watch lists, and in none of MaxCDCL's clause lists.
    - The fork files each variable it forces under the variable's level and frees the reason when a backtrack undoes the variable (`pcFreeReasons`, called by `cancelUntil`). It reads the reason from MaxCDCL's record next to the variable, which garbage collection keeps up to date.
    - A conflict clause is freed once its conflict is handled, or filed like a reason if MaxCDCL turned it into one (`pcFlushConflicts`, called by `search()` and at the start of every garbage collection). `cancelUntilBeginning` drops them all (`pcDropAll`).
    - The clauses carry `lastPoint` 0 as a tag (`pcTemp`), a value that no clause of MaxCDCL has, and `reduceClause` skips them: the conflict analysis would otherwise strengthen them in place, which detaches and reattaches a clause.
    - `reasons_freed` in the `c acdc-fixed` line counts the freed clauses.
    - The switch `-acdc-keep-reasons` (with `-acdc-fixed`) keeps the behaviour before C12, so that both can be compared within the current fork: the clauses are learned clauses of the local tier, attached and bumped. On six instances its search is identical to that of commit caf2539 (9 Nov).
  - One change outside the constraints, also only with the switch: when a new solution in `search()` leaves UB = 1, the free soft literals are hardened at level 0, as `solve_()` does before a try with UB = 1, because `lookahead_()` asserts that they are all assigned then. On 500 random Max 2-SAT instances, MaxCDCL without the switch never took this path; with the switch, one instance did and stopped at that assertion (7 Nov).
  - At the end and at SIGTERM, it prints one line `c acdc-fixed {...}`.
  - The code is marked "MaxACDC" in `core/Solver.h`, `core/Solver.cc` (the end of the file, `propagate()`, `lPropagate()`, `search()`, `addHardClausesForSoftClauses()`, and since C12 `cancelUntil()`, `cancelUntilBeginning()`, `relocAll()` and `reduceClause()`) and `simp/Main.cc`.
- The switch `-acdc-dump` (C04, step 3), used with `-acdc-fixed`. At the start, it prints the literals fixed at level 0, the variables MaxCDCL has already eliminated or substituted, and for every variable its constraint or why it has none, as `c acdc-dump ...` lines. `tools/analysis/c04_recompute.py` recomputes them from the instance.
- The switch `-acdc-clauses=N` (C14, way (a)), used with `-acdc-fixed`, default 0 (off). A constraint whose family has at most N clauses is written as permanent clauses, once, at the end of `pcInit()`, and our check never sees it (no entry in `pcPref` and `pcOcc`).
  - The family is the set of minimal sets of terms whose weight exceeds the bound, each as a clause of ℓ_v and the negations of its terms (`pcWriteFamily`, `pcCovers`). With equal weights these are the C(|T|, b′ + 1) sets.
  - The clauses are ordinary hard clauses: allocated, pushed to `clauses` and attached, as MaxCDCL writes its soft-literal clauses (`createHardClausesFromLits`). They enter after the elimination of the parsing stage, which has run when `pcInit()` does; a constraint that mentions an eliminated or substituted variable keeps the check, which skips it (`pcGone`). The later steps of `initialization()` and the elimination that `search()` runs at its simplification points treat them as original clauses.
  - A constraint whose family has more than N clauses keeps the check, so both modes can meet in one instance. A ceiling of 3,000,000 clauses in all, fixed in the code, stops a large N from filling the memory.
  - The `c acdc-fixed` line gets `as_clauses` (constraints written as clauses) and `family_clauses` (their clauses); `constraints` still counts all constraints.
- The switch `-acdc-lookahead` (C13), used with `-acdc-fixed`, default off. It lets the first phase of the lookahead (`lookahead_`) use the constraints, with running counts of their true terms (`solver/PLAN.md`, C13, and Lemma L in `notes/practical_design_notes.md`). The second phase, `furtherLookahead` in `FurtherLA.cc`, which also calls `propagateForLK`, does not use them.
  - Data (step 1, 11 Nov), built at the end of `pcInit()`: for each literal, the entries (constraint, weight) of the constraints in which it is a term, packed in one array (`lkStart`, `lkEntries`); for each constraint, `lkThr`, its bound minus its largest term weight, above which its count may act; and the counts (`lkCnt`, `lkBase`). `lkInit()` checks the data against `pcOcc` and `pcTerms`, and the run stops with a message if they disagree.
  - The mode (step 2, 11 Nov). `LkGuard` in `lookahead_` calls `lkBegin()` when the first phase starts and `lkEnd()` on every way out. `lkBegin()` counts the true terms of each constraint from the assignment; a constraint whose preferred literal is true, or that mentions a gone variable, gets a count that never passes its threshold. `propagateForLK` calls `lkPropagateLit()` for each literal it takes off the trail, after the clause loop and only without a conflict or a falsified soft clause: the literal's weight is added to the counts of its constraints, and a constraint whose count has passed its threshold runs `lkAct()`. That counts the true terms again from the assignment and applies the rules of Lemma L: K1, a term that no longer fits is forced false; K2, a conflict; K3, the preferred literal is forced.
  - The explanation of an inference is a minimal set of true terms, the earliest on the trail first (`lkCollect`, `lkChoose`), written as a temporary clause (`lkAlloc`): non-learned, never attached, tagged `pcTemp`. `lkReset()` frees it and copies the counts back from `lkBase`, after each `lookbackResetTrail` of the first phase and after its loop, where the trail is always cut back to `trailRecord`. A conflict of two literals is a binary conflict (`CRef_Bin`). An inference with no premise assigned in the call is skipped (`lkInCallPremise`): the analysis of the lookahead traces every conflict back to the literals it assumed, and a consequence of the node alone is the main search's to draw.
  - The `c acdc-fixed` line gets `lk_constraints` and `lk_entries` (the data), and the counters of the mode (step 2, extended in step 3, 11 Nov). The funnel, in the order of the work: `lk_updates` (counts updated: one for each constraint that a literal taken off the trail is a term of), `lk_checks` (a count passed its threshold, so `lkAct` ran), `lk_acts` (a rule applied: K1, K2 or K3), `lk_forced` (literals forced, by K1 and K3), `lk_conflicts` (K2), `lk_skipped` (an inference left out for the premise rule), `lk_explained` (temporary clauses built), `lk_binary` (conflicts of two literals, which have no clause) and `lk_leaked` (clauses left, not expected, 0). The outcome: `lk_calls` (calls of the first phase), `lk_contras` (contradictions it traced back; each becomes a group, a fix or a unit), `lk_contras_used` (those whose trace-back read an explanation of the mode), `lk_ub_cuts` (calls that ended in a UB-cut, i.e. the lookahead showed that the upper bound at the node is not above the incumbent; the same as `nbSuccLK`) and `lk_ub_cuts_used` (UB-cuts of calls with at least one contradiction used).
  - What "used" means (step 3). The trace-back (`lookbackResetTrail`, and `simplelookback` with `collectAssumedLits` at level 0) calls `lkSee()` on every reason clause and conflict clause it reads; a clause tagged `pcTemp` sets `lkUsed`, and `lkBinMine` marks a conflict of two literals as the mode's, which has no clause. `lkContradiction()` counts the contradiction after the trace-back. So a contradiction is used if its derivation, as far as the trace-back goes, contains an inference of a constraint; that does not say that no other derivation exists. Neither counter shows that a constraint was necessary: `lk_ub_cuts_used` is close to `lk_ub_cuts` when a call finds many contradictions, and `lk_contras_used / lk_contras` is only an upper bound on the share of contradictions that need a constraint. They show that the code ran, which is what the gate wants (`solver/PLAN.md`, C13, step 3). Asserted at every end of a call (`lkEnd`): `lk_explained + lk_binary = lk_forced + lk_conflicts`, `lk_contras_used ≤ lk_contras`, `lk_ub_cuts_used ≤ lk_ub_cuts ≤ lk_calls`, and `lk_ub_cuts` equals `nbLKsuccess`.
- `o` lines are flushed when they are printed, in every configuration (`search()`, the SCIP branch of `solve_()`, and `simp/Main.cc` for a given initial bound; marked "MaxACDC"). MaxCDCL does not catch SIGTERM, so a run killed at the timeout lost the `o` lines still in its output buffer, and the runner recorded a stale best cost (7 Nov). The search is unchanged.
- SIGTERM is caught in every configuration (C04, step 4; `simp/Main.cc`, marked "MaxACDC"). At the end of a run, MaxCDCL prints its summary statistics (restarts, conflicts, decisions, propagations, CPU time); a run killed at the timeout lost them, except with `-acdc-count` or `-acdc-fixed`, which already caught SIGTERM. Now every run prints them at SIGTERM, as at SIGINT, and the handler flushes the output before `_exit()`. The search is unchanged: on 7 instances, in both configurations, the `o` lines, the solution and the conflict and decision counts are identical before and after (7 Nov).

## Build

On macOS, without SCIP: `make -C code/simp` gives `code/simp/maxacdc`. After changing a header, run `make -C code/simp clean` first: the Makefile does not rebuild every object file that includes the header, and objects built against an older class layout make the binary crash. Without options, this binary is the configuration MaxCDCL2026 of the evaluation. It handles unweighted instances only: on a weighted file in the 2022 format, it stops at the assertion `weight == 1`.

## Exactness

Every change must pass the exactness harness against brute force, run in `solver/`:

```bash
python3 tools/fuzz.py --solver maxacdc/code/simp/maxacdc --configs tools/fuzz_configs_maxacdc.txt --unweighted --exit-codes 20,30 --save-dir tests/regressions_maxacdc --count 1000
```

```bash
python3 tools/fuzz.py --solver maxacdc/code/simp/maxacdc --configs tools/fuzz_configs_maxacdc.txt --unweighted --max2sat --exit-codes 20,30 --save-dir tests/regressions_maxacdc --count 1000
```

The second run draws Max 2-SAT: soft clauses of one or two literals and no hard clauses. Only there do the constraints of `-acdc-fixed` act often: on about half of its instances, against 1 in 300 on the default draw, whose hard clauses and longer clauses leave few variables a constraint (7 Nov).

The unchanged fork passed 1,000 random instances (seed 1) on 2026-11-05.
