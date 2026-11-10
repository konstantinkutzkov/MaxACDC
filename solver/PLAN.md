# Solver work plan

This file tracks the engineering work on the exact Max-SAT solver with pruning constraints. The design discussion is in `notes/practical_design_notes.md` and `notes/practical_handoff.md`. Part 2 (from 5 Nov) builds MaxACDC on MaxCDCL; part 1 is AccuSolver, the DPLL prototype.

## Part 2: MaxACDC (from 5 Nov)

MaxACDC, Max-SAT with Accumulating Comparison-Driven Constraints, adds the pruning constraints to MaxCDCL 2026. AccuSolver stays as the prototype. The runner, the exactness harness, the data sets and the baselines of part 1 serve MaxACDC too, and part 1's conventions apply unless this part says otherwise.

### Why

In the finished T20 runs, the MaxCDCL family was 5–10× faster than AccuSolver on the Borchers sets. AccuSolver lacks the branching heuristics, clause learning and hardening that MaxCDCL has. The constraints are meant as a new technique on top of such a solver, so they go into MaxCDCL itself.

### Approach (5 Nov; revised 6 Nov)

Notation: ℓ is the literal that a conflict refutes, ℓ_v the preferred literal of a variable **v**, and p_c only the dummy variable of a soft clause c (see "What MaxCDCL requires"). The fork's code calls the refuted literal `p`, as MiniSat does.

There are two designs (decided 6 Nov). The default is the fixed orientation; the incumbent version is the variant it is compared with. The two are not combined: on a tie, C(ℓ_v) and an incumbent-based C(¬ℓ_v) could exclude both an assignment and its flip, so combining them would need its own proof.

**The default: fixed orientation.**
- Each variable **v** gets one preferred literal ℓ_v and the single constraint C(ℓ_v), which restricts the branch ℓ_v = 0; C(¬ℓ_v) is never used. The argument is the one in the paper's correctness proof for LiteralGap (Lemma 3.1 in these notes): among the optimal assignments, take one with the most variables at their preferred values. For a variable on its nonpreferred side, the flip cannot gain, by optimality, and cannot tie, since it would give another optimum with one more preferred value. So the flip strictly loses, and the assignment satisfies every C(ℓ_v).
- C(ℓ_v) is the C(v) of Lemma 2.4 for v = ℓ_v (Lemma 2.4′ with hard clauses), computed once on the original formula. It acts whenever ℓ_v = 0, whether set by a decision or by propagation, without any condition: no refutation, no mark, no β′. Its reasons are ¬ℓ_v and the true terms, so they stay short.
- It is not justified by the incumbent: it may exclude optimal assignments, but always keeps one. MaxCDCL then solves F with the constraints added, whose optimum is OPT(F), and its learned clauses are valid for that formula.
- Postponing and swapping. A variable may stay without a constraint until a heuristic gives a clear preference, and its constraint may be swapped for the other one, as long as it has never been used in any inference: it has forced no literal, caused no conflict, and entered no bound or sum. Then nothing learned or pruned depends on it. At the end, every constraint that was used belongs to one orientation (variables never oriented take either literal), and Lemma 3.1 applies to it. Once used, the orientation of **v** is frozen. This needs one "used" flag per constraint. The simplest moment to orient or swap is a restart; a constraint added in the middle of the search can be violated at once at a lower level and then needs a backjump.
- The heuristic is free: correctness does not depend on how ℓ_v is chosen.
- The orientation heuristic (decided 7 Nov): start with the paper's rule. ℓ_v = v if the effective gap g_v = d₂(v) − d₂(¬v) + 2(d₁(v) − d₁(¬v)) is at least 0, else ¬v. g_v/2 is the expected gain of v when the other variables take uniform values, and the rule maximizes the requirement of the constraint under that assumption. Uniform values describe the leaves, not the search.
  - On Max-Cut every gap is 0, since each edge puts v once in a positive and once in a negative clause, so the rule orients every variable by its tie-break. The paper uses a different rule there, the side opposite to most already placed neighbors; in a solver, statistics from the search are the only stand-in for the placed neighbors.
  - Ideas for later. Weight each neighbor in the heuristic (the user's idea of weighting by frequency, refined in the discussion): frequency predicts when a neighbor is set, so how early a constraint can act, but the neighbor's value decides whether its term counts. Both can be measured in the search: how often and how early a variable is assigned, and its saved phase. Two-stage orientation: orient at the start the variables whose gap gives a clear preference, and postpone the others until the search has given phases, then orient them from these. The weights enter only the heuristic; the constraint keeps weight 1 per term, which makes it valid.
  - Every failed bound try at the start (see "What MaxCDCL requires") ends with a reset that removes all learned clauses and the trail. Nothing derived under the constraints survives it except the proven lower bound, which is valid for F, since the constraints keep an optimum. So after each failed try the orientation can be chosen anew, from the phases of the tries so far.
- Per-path orientation (Lemma 4.1 in these notes) is not safe with clause learning. Learned clauses are shared between paths, so clauses learned under C(ℓ) can exclude the optimum that C(¬ℓ) keeps on another path, and restarts rebuild the tree anyway. It would need the condition under which C(ℓ) was chosen in every learned clause, which is what the incumbent version does with β′.

**The variant: the incumbent version.**
- A constraint is added only after a branch is refuted. When the conflict analysis after a bound conflict learns the clause ¬β ∨ ¬ℓ, which refutes β ∧ ℓ, MaxACDC may add the constraint ¬β′ ∨ C(ℓ), with β′ as below. Under β′, propagation forces ¬ℓ, so C(ℓ) acts in the second branch.
- C(ℓ) is the C(v) of Lemma 2.4 for v = ℓ (Lemma 2.4′ with hard clauses, design notes, Section 1), computed on the original formula. In Max 2-SAT it contains only literals of original variables, never a p_c.
- Every assignment that the constraint excludes is no better than its flip, which sets ℓ to 1 and lets the p_c follow. The clause ¬β′ ∨ ¬ℓ follows by resolution from the learned clause and the reasons used for β′, so β′ ∧ ℓ is refuted too, and the flip keeps β′. So the flip lies in a refuted region, and the excluded assignment is no better than the incumbent. The constraint is therefore justified by the incumbent, like MaxCDCL's own clauses from bound conflicts. It stays valid after backjumps and restarts, whatever preferences other restarts use.
- β′ is β with every literal that the flip of ℓ can change replaced by the other literals of its reason, repeated until none is left. Each step goes back along the trail, so this ends.
  - In Max 2-SAT these are the true p_c of soft clauses c that contain ¬ℓ: after the flip, c depends on its other literal, which may be false. A true p_c of a clause with ℓ stays true, and a p_c of a clause without ℓ's variable does not change. A false p_c of a clause with ℓ's variable cannot be in β: it would fix ℓ's variable at an earlier level.
  - Literals of MaxCDCL's cardinality variables (see "What MaxCDCL requires") are replaced the same way. If such a literal is a decision, it has no reason, and nothing is added.
  - When nothing is replaced, β′ = β, and the constraint is exactly as general as the learned clause. The decisions above ℓ would also be a valid condition, but a much less general one, as in the decision scheme of clause learning.
- Storage (6 Nov). C(ℓ) does not depend on β′, so it is stored once per literal. Per conflict, only the condition is kept, as the clause ¬β′ ∨ ¬ℓ with a mark: MaxCDCL's own learned clause when β′ = β, the resolvent otherwise. C(ℓ) acts while a marked clause forces ¬ℓ, with the reasons β′ and the true terms. Missed case: if ¬ℓ is already set when β′ becomes true, the clause forces nothing and C(ℓ) is not activated, although it would be valid; catching it needs extra watches on β′.
- Hard conflicts give nothing: after one, the flip is always blocked.
- The refuted branch plays the role of the first branch in DPLL. After the backjump, the learned clause forces ¬ℓ, which is the second branch, and the constraint acts there at once. Backjumping skips only levels whose branches would end in the same conflict, so the search stays exhaustive. After a restart, the learned clauses keep it exhaustive.
- A branch that ends with a new best solution gives no constraint: MaxCDCL then lowers the incumbent and restarts from the root (`cancelUntil(0)`).
- No residual formula has to be extracted. Written over the original soft clauses and conditioned on β′ ∧ ¬ℓ, C(ℓ) evaluated under the current assignment is the C(ℓ) of the residual formula: a satisfied clause drops out on both sides, and a clause reduced to a unit moves a constant into the bound.
- If ℓ is a literal of an auxiliary variable, a p_c or a cardinality variable (see below), nothing is added.
- Besides pruning, a tight constraint forces its open terms, which MaxCDCL's lookahead can then use for a stronger bound.

### What MaxCDCL requires (read from its code, 5 Nov)

- **Dummy variables.** MaxCDCL replaces each non-unit soft clause c by a new variable p_c, with p_c ⇔ c (`createHardClausesFromLits`), so that every soft clause becomes a unit. It never branches on the p_c. A flip of v is meant in the original formula: flip v and re-evaluate the p_c. The hard part of C(ℓ) uses only the original hard clauses. The design notes state the lemma in this form ("MaxCDCL's extended formula"), and `tools/analysis/c03_lemma_toys.py` checks it by brute force.
- **Cardinality variables (6 Nov).** At the root, whenever the incumbent has improved, MaxCDCL 2026 adds the constraint that fewer soft clauses are falsified than in the incumbent, over the open soft literals, if its encoding is small (open soft literals × bound ≤ 10,000). The encoding has new variables (sequential counter in `Sinz.cc`, totalizer in `addCardinalityConstraintsMTO`), and MaxCDCL branches on them (`newAuxiVarForCardinality`). So not every decision is an original variable, and a flip can change what these variables count.
- **Bound search at the start (7 Nov).** Without a given bound, MaxCDCL 2026 first tries the bounds UB = 1, 2, 4, … on the cost. After a failed try, `cancelUntilBeginning` resets the trail, the eliminated variables and the equivalences, and removes all learned clauses; then the bound is doubled or bisected. On `gnp-d10_s1` in step 1, the tries UB = 1 to 32 failed, and UB = 64 gave the first solution, cost 63, after 326 of the run's 3,539 conflicts (39 restarts in 0.36 s). So the first solution does not come from a conflict-free first descent, but phases are saved from the start.
- **Lookahead (7 Nov).** The bound computation (`lookahead`, `propagateForLK`, `lPropagate` and others) assigns literals on the same trail with its own propagation and resets the trail itself, without `cancelUntil`. Counts kept for the constraints must therefore be updated only in the main `propagate()`, and undone in `cancelUntil` and `cancelUntilBeginning`.
- **Reasons.** The conflict analysis is MiniSat-style, so a constraint that propagates supplies a reason clause. MaxCDCL's own cardinality reasoning (`Sinz.cc`) creates its reason clauses when it propagates (`createNattachClause`, then `uncheckedEnqueue`); reasons built only when the conflict analysis asks for them would change the 31 places in `Solver.cc` that read reasons. Clauses learned through such reasons are valid for F with the constraints in the default, and justified by the incumbent in the variant.
- **Simplification during the search.** `search()` calls `eliminate` and `eliminateEqLits`. A constraint that mentions an eliminated or substituted variable is dropped first. Dropping is always safe.
- **Names.** MaxCDCL minimizes the cost, so in its code UB is the incumbent's cost and LB the lower bound. These notes keep the names of part 1.

### Status of part 2

| ID | Title | Status | Depends on | Discuss |
|---|---|---|---|---|
| C01 | Fork of MaxCDCL 2026 | closed | – | |
| C02 | Exactness harness for the fork | closed | C01 | |
| C03 | Constraints at bound conflicts, observed only | merged into C04 | C02 | |
| C04 | The constraints for Max 2-SAT | open | C02 | |
| C05 | Ablation | merged into C04 | C04 | |
| C06 | General Max-SAT | open | C04 | yes |
| C07 | Weighted instances | open | C04 | yes |
| C08 | Sums of constraints | open | C04 | yes |
| C09 | When to use the constraints | open | C04, C10 | yes |
| C10 | How the constraints change MaxCDCL's search | closed | C04 | |
| C11 | Where the time per conflict goes | closed | C10 | |
| C12 | Reasons only for the conflict analysis | closed | C11 | |
| C13 | The constraints in the lookahead's bound | parked | C12 | yes |
| C14 | The constraints as clauses | open | C12 | yes |

Order of work (the user, 8 Nov): all tickets stay in view, with a general trajectory, and existing tickets are updated as work changes them; concrete plans cover only one or two tickets, since working on a ticket often creates new ones.
- Concrete now: C14, way (a) on the small side first (the user, 10 Nov: "let us first see the results from way a)"). Then the large side, C13, if (a) shows that reaching the lookahead is what the stored clauses gave. The incumbent variant of C04 (its steps 2 and 3) waits: the user calls C14 the most important question (9 Nov).
- General trajectory, revised as we go:
  1. Settle the design for Max 2-SAT: C12 (closed 10 Nov), the constraints as clauses (C14), the variant of C04, the sums of C08, and the constraints in the lookahead's bound (C13, the large-family side of C14's rule, placed after C14's first step).
  2. Widen the scope: weighted instances (C07; the spin glasses need it) and general Max-SAT (C06).
  3. The evaluation for the paper: C04 step 4 with long timeouts and several seeds, with T20's baselines folded in.
  4. The on/off test of C09, trained on the evaluation's runs.
- The trajectory stays high-level; it and the other tickets are rechecked only when a ticket closes (the user, 8 Nov).
- (The earlier order of 7 Nov: C10 and C11, both closed; then C12, the variant, C08, and C09 last.)

When a ticket closes, update its status here and commit locally with the message `Cnn: <title>`.

### Tickets of part 2

**C01 Fork of MaxCDCL 2026.**
- Copy the source of MaxCDCL 2026, the unweighted solver in `external/maxcdcl-2026/`, into `maxacdc/` as tracked files. Keep its MIT notice and README.
- Build it on macOS without SCIP, as in `external/README.md`. The binary is `maxacdc`.
- Add it to the runner like the other external solvers.
- Done when the unchanged fork gives the same results as MaxCDCL in the finished T20 runs on the generated and Borchers sets.
- Result (5 Nov):
  - `maxacdc/FORK.md` records what was copied and the two changes: the binary's name and the file permissions.
  - `tools/grids/c01_fork.toml` ran the fork on the 128 unweighted generated and Borchers instances, with 4 parallel jobs (`results/c01_fork.csv`). `tools/analysis/c01_compare.py` compares it with MaxCDCL's T20 runs.
  - Every instance that both solved has the same optimum. The fork also solved `paper-unbiased_s8` in 58.2 s, where MaxCDCL had timed out at 60 s; its optimum, 318, is the one AccuSolver and enMaxCDCL proved.
  - Per set, the fork's median time was 2–17% lower, which fits the lighter load: 4 parallel jobs instead of 8.

**C02 Exactness harness for the fork.**
- `tools/fuzz.py` runs AccuSolver configurations on small random instances against brute force. Extend it to an external command line, here the fork with its own configurations, and to MaxCDCL's output.
- The instances are unweighted, with hard clauses and clause lengths 1–4.
- Done when the unchanged fork passes.
- Result (5 Nov):
  - `tools/fuzz.py` got `--unweighted`, which gives every soft clause weight 1, and `--exit-codes`. The fork exits with 30 for an optimum and 20 for unsatisfiable hard clauses.
  - `tools/fuzz_configs_maxacdc.txt` lists the fork's configurations, so far only the default. `tools/check.py` already read MaxCDCL's 0/1 string on the `v` line.
  - `tests/fake_external.py` now also prints that line, and two new tests cover the two options.
  - The unchanged fork passed 1,000 random instances against brute force (seed 1); 5 of the first 300 have unsatisfiable hard clauses. Its failures would be saved to `tests/regressions_maxacdc/`, apart from AccuSolver's. The command is in `maxacdc/FORK.md`.

**C03 Constraints at bound conflicts, observed only.** Merged into C04 (5 Nov). A dry run that computes the constraints, counts them and discards them would show neither whether they are computed correctly nor whether they help. Its one useful part, a check for a show-stopper, is step 1 of C04.

**C04 The constraints for Max 2-SAT.** Four steps, in this order.
1. **A quick count, before building anything.** At each bound conflict, count how often the refuted literal ℓ is an original variable, and how loose C(ℓ) is right after the backjump. If ℓ is almost always an auxiliary literal, or C(ℓ) almost always far from tight, we rethink before step 2.
   - Done (5 Nov). The fork's switch `-acdc-count` (named `-c04-count` until 7 Nov) counts without changing the search: the improving solutions and conflict counts are the same as without it, and the exactness harness passes in both configurations. `tools/grids/c04_count.toml` ran it on the 128 unweighted generated and Borchers instances; `tools/analysis/c04_count.py` sums the counts per set.
   - No show-stopper. Of 3.2 million conflicts, 82% are bound conflicts. Their ℓ is a literal of an auxiliary variable (a p_c or a cardinality variable) in only 3% (at most 17%, on `gen-gnp-d4`), and a decision in 97% of the rest. β has 13.9 literals on average.
   - Right after the backjump, C(ℓ) is violated in 5% of cases (the branch would be pruned at once) and tight in 6%, where it forces 4.1 literals on average. It is loose in 89%, and nearly all of those could still act later in the branch: their slack is below the number of their open terms.
   - It acts at once most often on `gen-maxcut-reg3` (7% violated, 29% tight) and `gen-gnp-d4` (15%, 19%), and least on the paper's classes (at most 2% and 1%) and Borchers 3-SAT (never). Whether the loose ones act later can be seen only with step 2.
2. **The constraints.** Decided 6 Nov (Approach): the default first, then the variant.
   - Default, fixed orientation: compute C(ℓ_v) once per variable from the original formula, and keep it active while ℓ_v = 0. In Max 2-SAT every term is a literal of an original variable. The preferred literal comes from the paper's rule, the sign of the effective gap g_v (decided 7 Nov); it may be postponed, or swapped while unused.
   - Variant, incumbent version: C(ℓ) stored once per literal, and a mark on the clause ¬β′ ∨ ¬ℓ at each bound conflict whose ℓ is a literal of an original variable, unless β′ cannot be formed. C(ℓ) acts while a marked clause forces ¬ℓ. The first proposal, a separate linear constraint per conflict with heavy condition literals, is dropped: every assignment to its condition literals, about 14 per constraint, would update its counters, and it would need its own deletion policy.
   - Both: propagate with counters, give the conflict analysis reason clauses (¬ℓ_v and the true terms in the default, β′ and the true terms in the variant), and drop constraints before `eliminate` and `eliminateEqLits`.
   - A switch turns each design on. Without them, the fork behaves as MaxCDCL.
   - **First version (decided 7 Nov): simple and safe.** The default only.
     - The orientation is fixed at the start for all variables by the paper's rule, with no postponing or swapping.
     - A variable gets C(ℓ_v) only if it occurs in no hard clause and in no soft clause with more than two literals. Then every term is a literal of an original variable and no flip is blocked, so the version is sound on any input; on the generated and Borchers 2-SAT sets every variable qualifies.
     - Reason clauses are created when a constraint propagates, as MaxCDCL's cardinality reasoning does, so the code that reads reasons stays unchanged.
     - The hooks: `propagate()` (update the counts; a tight constraint forces its open terms, a violated one returns a conflict clause); `cancelUntil` and `cancelUntilBeginning` (undo the counts); before `eliminate`, `eliminateEqLits` and `moreEliminateEqLits` (drop the constraints that mention affected variables; dropped constraints stay dropped).
     - The counts are updated only in the main `propagate()`, so the constraints take no part in the lookahead's bound.
   - **Later, after the first version works:** the orientation from search statistics, with postponing and swapping and the "used" flags, including re-orientation after each failed bound try; reasons built only on demand if the eager ones are slow; the constraints in the lookahead's bound (now C13); the variant; the general case (C06).
   - **Done, first version (7 Nov).** The fork's switch `-acdc-fixed`, described in `maxacdc/FORK.md`. All switches of MaxACDC are named `-acdc-<something>`. Unlike the plan above, no counts are kept: MaxCDCL's other routines assign and undo literals on the trail without `cancelUntil`, so a check recounts the true terms, and only the main search's propagation (`lPropagate`) checks.
     - The checks found two bugs, both fixed. A variable fixed at level 0 before the constraints were built had lost the hard clauses that block its flip, and its constraint excluded the optimum; such variables now get no constraint. And with the constraints, a new solution could leave UB = 1 in the middle of a try, where MaxCDCL's lookahead asserts that all soft literals are hardened; the fork now hardens them there, only with the switch.
     - Soundness: the exactness harness passes (seeds 1 and 2, 1,000 instances × 3 configurations each). Its instances have hard clauses and clauses of up to four literals, so few variables get a constraint. A separate check on 1,000 random unweighted Max 2-SAT instances against brute force, where the constraints acted in 426, passes too. It is now the harness's mode `--max2sat` (7 Nov): soft clauses of one or two literals and no hard clauses. There the constraints act on about half of the instances, against 1 in 300 on the default draw.
     - First look, 12 instances (one per set), 30 s each, one run at a time. Same optimum wherever both finished. On G(n, p), the constraints cost conflicts and time (`gnp-d16_s1`: 7,806 against 5,389 conflicts, 2.9 against 1.4 s). On Max-Cut they help: `maxcut-reg3_s1` is solved in 15.5 s, against no result within 30 s, and `maxcut-reg4_s1` needs 31,252 against 47,937 conflicts (8.3 against 10.2 s). On Borchers 2-SAT, `p2600` needs 3,508 against 5,241 conflicts, and `p2400` about the same. On `paper-biased_s1` and `paper-unbiased_s1` no constraint ever acts.
     - Costs at the timeout were not comparable: without the switch, the fork does not catch SIGTERM, and the `o` lines still in its output buffer were lost (`paper-biased_s1`: recorded 303, the run reaches 257). Fixed on 7 Nov: the fork now flushes each `o` line in every configuration (`maxacdc/FORK.md`). The timed-out rows of this first look are not used.
3. **Two checks.**
   - Soundness: the exactness harness (C02) passes with the constraints on, on its default draw and with `--max2sat`, where the constraints act. A constraint that excludes too much shows up as a wrong optimum.
   - Exactness: on small instances, the fork prints every constraint it uses (its literal, β′ in the variant, the terms and the bound), and a script recomputes each one independently from the instance (and, in the variant, from the learned clause), as `tools/analysis/c03_lemma_toys.py` does. This catches a constraint that is sound but not the intended one, for example one with a term missing.
   - Done for the default (7 Nov).
     - Soundness: after the last change below, the harness passes with seeds 1 and 2 on both draws (1,000 instances × 3 configurations each).
     - Exactness: `-acdc-dump` prints at the start the level-0 literals, the variables MaxCDCL has already eliminated, and every variable's constraint or why it has none; `tools/analysis/c04_recompute.py` recomputes them from the instance. On instances with hard clauses and at most 20 variables, it also tests exactly, over all assignments, that no variable with a constraint can break a hard clause by a flip, the property soundness needs.
     - No difference on 4,000 harness instances (1,000 of each draw, seeds 1 and 2; 14,671 constraints) and on the 128 benchmark instances (11,745 constraints), and no variable with a constraint whose flip can break a hard clause.
     - The recomputation led to one change: MaxCDCL keeps some clauses only partly reduced by the level-0 literals when the constraints are built, so the gaps depended on the order in which it read the clauses. The fork now reduces them itself.
     - It also explained why the fork can see fewer hard clauses than the file: by then MaxCDCL has eliminated some variables, replacing their clauses by resolvents, and dropped subsumed clauses. Both are sound for the constraints.
     - For the variant, this step is still to do.
4. **The comparison (formerly C05).** Run the fork without constraints, with the default and with the variant on the T17 sets, comparing decisions, conflicts and time.
   - **Pilot at 60 s (7 Nov), not results for the paper.** A 60 s timeout shows little about the optimality proof: MaxCDCL proves lower bounds only in its doubling phase (1, 2, 4, …) and then at the optimum. The evaluation for the paper is still to be planned with the user: hard instances, runs of hours, and a way to report progress.
     - `tools/grids/c04_compare.toml` ran the fork without and with `-acdc-fixed` on 273 instances, with 4 parallel jobs: the 128 of C01 and step 1, the MSE spin glasses and bipartite graphs, and the Biq Mac `pm1s` graphs (`results/c04_compare.csv`; tables from `tools/analysis/c04_compare.py`). Before it, the fork was changed to catch SIGTERM in every configuration, so that timed-out runs keep their conflict and decision counts (`maxacdc/FORK.md`).
     - Same costs wherever both finished, and the solved `pm1s` runs match the Biq Mac optima. Solved: 142 with the constraints against 139 without. Only with them: one 4-regular Max-Cut instance and two spin glasses; only without: none.
     - Gains on sparse Max-Cut. Medians, with against without, on the instances both solved: 4-regular 0.48 of the conflicts and 0.51 of the time (better on all 9); 3-regular 0.78 and 0.76; spin glasses 0.79 and 0.88 (fewer conflicts on 15 of 16); Borchers 2-SAT 0.85 and 0.78.
     - A loss on dense G(n, p): with degree 16, 1.48 times the conflicts and 1.81 times the time, on all 10. On the paper's classes the constraints act in only 2–5 of 10 runs and change nothing; Borchers 3-SAT gets none.
     - No gain on `pm1s`, although it is sparse (degree 7–10): 0.96 of the conflicts and 1.21 of the time. Why is open.
     - On the bipartite graphs, which neither configuration solves, the best cost at 60 s is lower with the constraints on 70 of 100 and higher on 16; the proven bounds are the same.
     - The constraints cost time per conflict: on the unsolved instances, 0.88 times the conflicts per second on the bipartite graphs, 0.84 on `pm1s` and 0.67 on the spin glasses.
     - The pilot cannot show whether the gain grows with n: each family has one size.
     - Decided after the pilot (user, 7 Nov): we are still designing MaxACDC, not evaluating it. The comparison for the paper waits until the design choices are settled. Its crucial observation, that the constraints change the path of the search, is ticket C10.
     - The user's reading (7 Nov): there is no conflict with the theory. The constraints were expected to help more on sparse formulas, where they are shorter; the theory's point is that no algorithm in time c^n with c < 2 and polynomial space was known for the dense classes. The user still expects dense classes, possibly random ones, where the constraints help in practice.
- Done when both checks pass and the comparison table exists.

**C05 Ablation.** Merged into C04 as its step 4 (5 Nov).

**C06 General Max-SAT (discuss first).**
- For soft clauses of length 3 or more, the terms [E = 1] need an extra literal or a weaker term.
- For hard clauses, the hard part of Lemma 2.4′.

**C07 Weighted instances (discuss first).**
- The same in WMaxCDCL 2026, which is a separate code base.
- A remark for choosing the next ticket (8 Nov): the spin glasses are among the most promising classes, and all 48 Biq Mac Ising instances are weighted, so the fork cannot read them. The comparison for the paper may need this ticket, or a decision about it, first.

**C08 Sums of constraints (discuss first; found 6 Nov).** At a node, the active constraints are those in force there (C(ℓ_v) with ℓ_v = 0 in the default; C(ℓ) whose marked clause has forced ¬ℓ in the variant), and their sum can prune where every single constraint is still satisfiable, through cancellation of complementary literals (the paper's "Infeasibility by summation"). The paper adds up all comparisons on a branch, because its analysis fixes the sum; in a solver nothing does. The problem: which active constraints to add up, and with which weights, so that the sum prunes much and its reason stays short. What we know so far:
- Any nonnegative combination of active constraints is valid.
- There is no monotonicity: adding a constraint raises the bound by its slack, so a subset whose sum is infeasible can become feasible in a larger sum. Example: x + y ≤ 0 and ¬x + ¬y ≤ 0 sum to 2 ≤ 0, but with z₁ + z₂ ≤ 5 added the sum is z₁ + z₂ ≤ 3 after cancellation.
- The best weights for an infeasibility test come from an LP: some weighted sum has a negative bound after cancellation exactly when the LP relaxation of the active constraints over [0, 1] is infeasible (Farkas' lemma). Likely too expensive at every node.
- Cancellation needs complementary literals: C(ℓ₁) and C(ℓ₂) cancel on u when u ∈ N(ℓ₁) ∩ N(¬ℓ₂). So the natural candidates for a sum are constraints whose literals have common neighbors of opposite sign.
- A small subset also gives a short reason for the conflict analysis. In the default, each constraint in a sum adds only ¬ℓ_v and its true terms.
- A sum is kept with two coefficients per variable: adding or removing a constraint costs its size, and an assignment updates its variable's contribution in O(1). A sum does not replace the single constraints: one violated constraint can disappear in a sum when the others have slack.
- The single constraints of C04 are the baseline that any sum must beat.

**C09 When to use the constraints (discuss first; 7 Nov).** The fast test of the JAIR goals: whether pruning constraints will help.
- Per instance, constraints on or off (the user, 7 Nov): the decision a practitioner needs. Only for hard, larger instances, where a preprocessing step of, say, 30 s pays off. A classic, fast ML model, trained on runs with and without the constraints. Its features come from the formula and from the constraints, which the default design builds at the start.
- With the constraints on, heuristics decide which ones to keep, possibly also with a simple classifier.
- Points from the discussion (7 Nov):
  - The baseline to beat is a threshold on the effective degree (0.92 in T18, with AccuSolver).
  - A label per instance needs two long runs, so the long runs of the evaluation should also record the features. Cross-validation holds out whole families, since the instances of a family are alike.
  - Labels per constraint are cheap: how often each constraint forces a literal or causes a conflict.
  - Structural features take milliseconds. 30 s only make sense for a short probe, and early in a run the search is mostly finding solutions, not proving the optimum.
  - Sparseness alone is not enough: in the pilot of C04, the Biq Mac `pm1s` graphs (degree 7–10) show no gain.
- The candidate features and tests of T25 (part 1) carry over.
- After C10: the test should predict systematic effects of the constraints, not the random variation of the search.

**C10 How the constraints change MaxCDCL's search (7 Nov).**
- The observation, from the pilot of C04 step 4: the largest losses come with 1.5–1.6 times the conflicts (`maxcut-reg3_s5`, `pm1s_80.1`, `gnp-d16_s9`), not from the cost of checking the constraints. In a tree search with a fixed branching order and no learning, a cut only removes work. MaxCDCL instead learns its order and values from the conflicts, so a cut changes the path of the rest of the run. The channels, read from its code:
  - branching order: every conflict raises the activity of the variables in the clauses its analysis resolves, our reason clauses included (VSIDS and CHB alternate);
  - values: phase saving reuses a variable's last value, so the literals our constraints force become saved values;
  - learned clauses: our reason clauses stay in the clause database and propagate later; the conflicts, the learned clauses and the backjump levels differ;
  - restarts: their timing depends on the conflicts;
  - randomness: at each node MaxCDCL draws a random number to decide whether to run its lookahead bound, and with the constraints a draw falls on a different node;
  - solutions: the constraints exclude some optima, so the sequence of improving solutions differs, and with it the bound constraint added after each.
- Goal: find out how much of the effect is random variation of the search, and how much the constraints steer it, and through which channel.
- Steps, in this order:
  1. **Seed variance.** First check that `-rnd-seed` (and `-rnd-init`, random initial activities) change the path. Then run the fork without and with `-acdc-fixed` with about 10 seeds on the instances of the pilot with the largest gains and losses, and measure the spread of conflicts and time per instance. If the plain fork alone varies by a factor 1.5 across seeds, every later comparison needs several seeds per instance. Agreed design (7 Nov): the three largest losses (`maxcut-reg3_s5`, `pm1s_80.1`, `gnp-d16_s9`) and the three largest gains (`maxcut-reg4_s10`, `_s4`, `_s7`), 10 seeds each, both configurations, a 10-minute timeout only as a guard (all six finished within 35 s in the pilot): 120 runs, about 10 minutes with 4 parallel jobs.
     - **Done (7 Nov).** `-rnd-seed` changes the path, and a seed reproduces its run. `tools/grids/c10_seeds.toml` gives each seed its own configuration, since the runner has no seeds for external solvers; `tools/analysis/c10_seeds.py` makes the table (`results/c10_seeds.csv`). All 120 runs found the optimum.
     - The search alone varies a lot: over the 10 seeds, the plain fork's conflicts vary by a factor 1.5–4.2 per instance (max/min), its time by 1.6–6.6. A single run per instance cannot measure the effect of the constraints, and the pilot's single-run ratios were off in both directions.
     - The pilot's losses in conflicts were noise. Medians over the seeds, with/without: `reg3_s5` 0.95, `pm1s_80.1` 1.09, `gnp-d16_s9` 1.12 (pilot 1.51–1.63); a run with the constraints beats a run without in 37–53% of the seed pairs, p 0.35–0.85.
     - Their losses in time are real but come from the cost per conflict, not from extra search: on `gnp-d16_s9` and `pm1s_80.1` a conflict takes 1.30 and 1.35 times as long with the constraints (time ratio 1.46 and 1.49, p 0.001 and 0.054). On the regular Max-Cut graphs it takes 1.02–1.11 times as long. Where the time goes is open: the constraints are checked only 4–9 times per conflict, against 2,500–8,000 propagations per conflict in MaxCDCL's lookahead, so the checks cannot explain it. The reason clauses enlarge the clause database (1.9 new clauses per conflict on `gnp-d16_s9`, but only 0.3 on `pm1s_80.1`), which is at most part of the story. A profile would show it.
     - The gains on 4-regular Max-Cut are real: 0.30–0.40 of the conflicts and 0.32–0.46 of the time, smaller than the pilot's single runs suggested (0.14–0.25), but a run with the constraints beats a run without in 99–100% of the seed pairs.
     - With the constraints, the spread over the seeds is smaller on the Max-Cut graphs (`reg4_s7`: a factor 4.2 without, 1.9 with).
     - Consequence: every later comparison runs several seeds per instance (10 gave clear answers here).
  2. **Shadow mode.** A new switch (name to be agreed, `-acdc-<something>`): the plain search runs unchanged, and the constraints are only checked. At each node, record whether a constraint would have cut it, and how much of the search below it the cut would have saved (the conflicts until the search backtracks above the node). This measures the pruning on the plain search's own path, without the change of path. Step 1 of C04 did a first version at bound conflicts only.
  3. Depending on 1 and 2: switch off one channel at a time, for example no activity bumps from our reason clauses, or reason clauses removed when the search backtracks over them, and see which channel causes the extra search.
     - A candidate (7 Nov): shorter reasons. The fork's reason and conflict clauses contain all true terms of the constraint, although a conflict needs only true terms whose weight exceeds the bound, and forcing a term t only true terms whose weight exceeds the bound minus t's weight. Longer reasons give longer, less general learned clauses and bump more variables. Also, every forced literal gets its own clause, so a tight constraint with many open terms creates many long clauses at once.
- Every run is discussed with the user first: instances, seeds, timeouts.
- Done when a note in `notes/results.md` explains the losses of the pilot: random or systematic, and through which channel.
- **Closed (7 Nov) after step 1**, with the user's agreement; the note is in `notes/results.md`. Step 3 is dropped, since the extra search was noise. The shadow mode of step 2 stays an optional later step. The shorter reasons, step 3's candidate, belong to the open question of where the time per conflict goes (C11).

**C11 Where the time per conflict goes (7 Nov).**
- The observation, from C10: with the constraints, a conflict takes 1.30 times as long on `gnp-d16_s9` (334 against 434 µs, medians over 10 seeds) and 1.35 times on `pm1s_80.1` (387 against 524 µs), but only 1.02–1.11 times on the regular Max-Cut graphs. The time per conflict is the run's time divided by its conflicts: everything between two conflicts, that is the decisions, the main propagation (about 50 propagations per conflict), MaxCDCL's lookahead bound (2,500–8,000 per conflict), the conflict analysis, the clause management and our constraints.
- The constraint checks cannot explain it: 4–9 per conflict, each reading at most 17 terms. Candidates:
  - the reason clauses, one per forced literal and per conflict of a constraint (1.9 per conflict on `gnp-d16_s9`, on top of MaxCDCL's one learned clause, but only 0.3 on `pm1s_80.1`): they enlarge the clause database that every propagation scans, the lookahead's included;
  - the changed path: how often and how long MaxCDCL runs its lookahead.
- Steps, in this order:
  1. **Profile.** macOS `sample` (as in T18) on the fork without and with `-acdc-fixed`, on `gnp-d16_s9`, `pm1s_80.1` and, as a control, `maxcut-reg4_s4`, one run at a time. From the samples, the time per conflict of each part of the search: the main propagation, the lookahead, the conflict analysis, the clause database management, and the constraints' own functions. The design of the runs is discussed with the user first.
  2. **Analysis.** Which part grows with the constraints, and why.
  3. **An easy fix, if one follows from step 2** (the user, 7 Nov). Candidates so far: shorter reasons, with only the true terms needed (C10); reason clauses removed once the search backtracks over the literal they forced, instead of staying in the clause database.
- **Steps 1 and 2 done (8 Nov).** `tools/analysis/c11_profile.py` (`run`, `parts`, `lines`) ran the 18 profiles one at a time; the raw reports are in `results/raw/c11_profile/`. CPU time per conflict, medians over the seeds 1–3, without and with the constraints, by part of the search:

  | part | `gnp-d16_s9` | `pm1s_80.1` | `maxcut-reg4_s4` |
  |---|---:|---:|---:|
  | total | 343 → 468 µs | 408 → 503 µs | 233 → 244 µs |
  | MaxCDCL's lookahead | 334 → 440 | 400 → 493 | 220 → 233 |
  | our constraints' own code | 0 → 1 | 0 → 1 | 0 → 0 |
  | clause database | 0 → 6 | 0 → 1 | 1 → 1 |
  | everything else | 9 → 21 | 8 → 9 | 12 → 10 |

  - The lookahead takes 94–98% of the time per conflict without the constraints, and nearly all of the extra time with them. Our constraints' own code costs about 1 µs per conflict.
  - Two mechanisms. On `gnp-d16_s9` the lookahead makes 11% fewer propagations per conflict (5,415 → 4,818), but each costs about 1.5 times as long. The lines that grow are those where the lookahead's propagation visits a clause in a watch list and looks for a new literal to watch (`propagateForLK`, `Solver.cc` 5772–5825). The suspects are our reason clauses: 1.94 per conflict, each with all true terms. On `pm1s_80.1`, with only 0.31 of our clauses per conflict, the lookahead does more work per conflict instead: 19% more propagations (6,968 → 8,265), and 55 µs more per conflict in `pickAuxiVar`, where it takes the next soft-clause variable to test from a heap and discards those already assigned or locked. Why the constraints make it discard more is open.
  - So "per conflict" is not a fixed unit: the constraints also change which conflicts happen, and on `pm1s_80.1` the remaining ones need more lookahead work.
- Why more clauses slow the lookahead's propagation (8 Nov, from MaxCDCL's own counter `lk_ticks`, which adds up the watch-list entries visited and the clause literals scanned in the lookahead's propagation; medians over the 10 seeds of C10):
  - On `gnp-d16_s9` a lookahead propagation does 4 times as much of this work with the constraints (3.0 → 12.1 ticks), on `pm1s_80.1` 1.4 times. The time per tick falls (19.6 → 7.7 ns on `gnp-d16_s9`; 27.4 → 21.8 on `pm1s_80.1`), so the extra steps are cheap ones. Cache misses would make each step dearer, so there is no sign of a cache problem; hardware counters (instructions per cycle, as in T18) would confirm it.
  - By the profiled lines, about 60% of the lookahead's extra time on `gnp-d16_s9` is in scanning a clause for a new literal to watch (`Solver.cc` 5797–5825), which grows with the clauses' length, and about 40% in visiting the watchers and loading their clauses (5772–5791), which grows with their number. Shorter reasons (b) attack the first part; fewer clauses (c) both.
- Step 3, the candidates (8 Nov):
  - (a) No activity bump for our clauses. Read from the code: the cleanup of the local tier (`reduceDB`, about every 15,000 conflicts, deletes half) ranks clauses by the activities of their variables and by their LBD, not by the clause's own activity; the clause activity only picks the clauses to simplify (`simplifyLearnt_local`, vivification of the most active eighth). Our clauses, bumped at creation (`pcAddClause`), are picked for simplification: on `gnp-d16_s9` it takes 7.0 µs per conflict with the constraints against 0.04 without. So (a) is a one-line fix worth about 7 of the 125 µs, and it does not make the cleanup delete our clauses sooner. Agreed by the user as safe (8 Nov).
  - (b) Shorter reasons, agreed with the user (8 Nov), then found to help little here. A reason for forcing a term t may drop a true term u only if w(t) − w(u) > slack, and a forced literal always has slack < w(t), so with equal weights every true term is needed. Only conflict clauses, where the true terms exceed the bound, can be shortened, and they are 6% of our clauses on `gnp-d16_s9` (0.115 of 1.94 per conflict). The weights are equal on G(n, p) (1) and on Max-Cut (2, two clauses per edge).
  - (c) Temporary reasons, not watched and freed on backtracking: the main candidate after the correction of (b). The database grows by up to 1.9 of our clauses per conflict between two cleanups, and the lookahead's propagation scans them. A trade-off: the lookahead does not check our constraints (it has its own propagation, `propagateForLK`), so the kept reason clauses are currently the only way their implications reach it; with (c) the lookahead loses them.
  - The user's objection (8 Nov): we infer clauses from our more complex constraints and then fix their cost by mimicking CNF propagation; we must first understand how propagation in our constraints should work. Step 3 beyond (a) waits for that design question: where the constraints propagate (the main search, the lookahead), when their implications are written as clauses for the conflict analysis, and what the solver learns from them. Settled for the reasons the same day: they are needed only by the conflict analysis, so (c) and (a) became ticket C12. Whether the constraints act inside the lookahead is open (question (B)).
- Done when the cause is known and recorded in `notes/results.md`, and the easy fix, if there is one, is in the fork, passes the exactness harness on both draws, and is measured over several seeds. The fix became its own ticket, C12 (8 Nov).
- **Closed (8 Nov)**, with the user's agreement; the note is in `notes/results.md`. The second mechanism, the lookahead's extra work on `pm1s_80.1`, stays open.

**C12 Reasons only for the conflict analysis (8 Nov).**
- The problem, from C11. For every literal our constraints force, and every conflict they find, the fork writes a clause at that moment and stores it in MaxCDCL's clause database like a learned clause. MaxCDCL then propagates it again as an ordinary clause: redundantly in the main search, where our own check derives the same literal, and in the lookahead, whose propagation visits and scans these clauses. On `gnp-d16_s9`, 1.94 of our clauses per conflict make a lookahead propagation 1.5 times as slow. The clauses are also picked for simplification (7 µs per conflict, (a) of C11).
- What a reason is for (discussed with the user, 8 Nov). MaxCDCL's conflict analysis replaces each forced literal of the current level by its causes until one literal of that level is left. For a literal our constraint forced, it needs only the list of causes: ℓ_v = 0 and the terms that were true when the literal was forced. Nothing is verified, and the list is read only if an analysis reaches that literal.
- The fix. The list is written when forcing, as now, but only for the analysis: a clause object that is never attached to the watch lists, so it never propagates, and is not in MaxCDCL's lists of learned clauses, so it is never simplified (which also does (a)). It is freed when the search no longer needs it. MaxCDCL's code that reads reasons stays unchanged. Writing the list only when an analysis asks for it would need changes at the 31 places that read reasons, and writing it is cheap: all our code, clause creation included, costs about 1 µs per conflict.
- To settle before coding:
  1. When to free a list. A reason can be freed once it is no longer the reason of an assigned literal (MiniSat's `locked`). MaxCDCL's chronological backtracking keeps some literals of the undone levels on the trail, with their reasons, so the check is per clause, not per level. A conflict clause of a constraint can become a reason too: when it has a single literal at the conflict level, MaxCDCL backtracks and forces that literal with the conflict clause as its reason (`FindConflictLevel`).
     - **Settled with the user (9 Nov).** A forced literal gets the highest level among its causes, which is the earliest level at which it could have been set (a delayed propagation keeps that lower level). `cancelUntil(k)` removes the literals set after level k began and puts back at once those whose level is at most k, with their reasons. So after a backtrack to level k, exactly the reasons whose literal has a level above k can be freed. The fork keeps one list per level of the variables whose reason it wrote (see 3 for why variables, not clauses), and a backtrack to level k frees the reasons of the variables in the lists above k, touching only what it frees. A conflict clause of a constraint that MaxCDCL turns into a reason is filed under the level MaxCDCL gives that literal; `cancelUntilBeginning` frees everything.
  2. Whether any MaxCDCL code keeps a reason or a conflict clause after the analysis, for example for its cores or its lookahead.
     - **Settled with the user (9 Nov).** Read from the code, two places:
       - Promotion: every clause the analysis uses goes through `updateClauseUse`, which moves a learned clause whose LBD improves into `learnts_core` or `learnts_tier2`. A temporary clause moved there would be a broken reference after it is freed. So our clauses are created as non-learned (`ca.alloc(ps, false)`): `updateClauseUse` never moves those, and MaxCDCL does not bump their activity. Side finding: in the current fork our clauses are learned clauses of the local tier, and some of them are moved this way into the longer-kept tiers, which adds to the database growth of C11.
       - `LHconfl` holds a conflict clause from the real propagation that `lookahead()` runs, until the analysis that follows; we free only at the next backtrack, after that analysis.
       - The other lists of clause references (`cardinalityC`, `isetClauses`, `hardens`, `softLearnts`, `hardLearnts`) only receive clauses that MaxCDCL creates itself.
       - The reason clauses are redundant with the constraints in the real search: each states one consequence of one constraint, and the constraint stays and is checked directly. The learned clauses that the analysis derives with their help stay, as now. The one exception is the lookahead, which does not check the constraints (C13).
       - **Wrong (found 9 Nov):** our check works in one direction only, a clause in every direction; see "What the stored clauses gave" below.
       - For the coding: MaxCDCL treats clauses of two literals specially in places (`pushTrueLitAt0`, `binConfl`); our reasons of two literals need a check there.
  3. Garbage collection (`relocAll`) moves clauses, and the fork's list of its temporary clauses must follow.
     - **Settled with the user (9 Nov).** MaxCDCL looks up reasons in its own clause memory (31 places read them), so our clauses must live there, the only thing they share with the learned clauses. A compaction (`relocAll`) copies the clauses still in use to a new block and updates the references it knows: clause lists, watch lists, and the reason recorded next to each set literal; at level 0 it drops the recorded reasons. A reason of ours may be moved while its literal stays set, so the fork's lists store the variables, not clause references, and at freeing time read the reason that MaxCDCL currently records next to the variable (nothing to free if it is empty). A conflict clause that never becomes a reason is freed at the backtrack after its analysis; that no compaction falls in between is checked during the coding.
- The new reasons replace the old ones under `-acdc-fixed`; the old behaviour stays available from commit 93d76df for the comparison.
- **Code (9 Nov)**, as designed, described in `maxacdc/FORK.md`. One more place turned up in testing: MaxCDCL's conflict analysis strengthens a reason clause on the fly when the resolvent subsumes it (`reduceClause`, from `analyze`, `getAllUIP` and `simpleAnalyze`), which detaches and reattaches it; our clauses are not attached, so this hit an assertion. They now carry a tag (`lastPoint` 0, which no clause of MaxCDCL has) and `reduceClause` skips them.
  - Quick check on 9 instances, one run each with the default seed, against the old version (a build of commit caf2539): without the switch the search is identical (same `o` lines and conflicts); with `-acdc-fixed` the same optimum everywhere, and the freed clauses add up to the forced literals plus the constraint conflicts.
  - A first observation, from single runs (noisy, C10): the time per conflict is back near the plain fork's (`gnp-d16_s9`: 7.6 → 4.2 s; `pm1s_80.1`: 6.4 → 3.4 s), but several instances need many more conflicts than with the stored clauses (`maxcut-reg4_s5` 10,356 → 20,680, `maxcut-reg3_s7` 18,719 → 31,224, `p2500` 6,636 → 15,943). So the stored clauses may have been helping, possibly in the lookahead; the measurement over seeds has to show it.
  - The exactness harness passes on both draws, seeds 1 and 2 (1,000 instances × 3 configurations each, 9 Nov).
  - For the comparison, the old behaviour is a switch of the fork, `-acdc-keep-reasons` (the user's choice over a separate old build, 9 Nov): both can be compared within the current fork at any time, and C13 can use it. Its search is identical to commit caf2539 on six instances, and it is a configuration of the harness.
  - The measurement (agreed 9 Nov): the six instances of C10 and `p2500`, seeds 1–10, the plain fork, the kept and the new reasons, in one session with 4 parallel jobs, a 10-minute timeout only as a guard (`tools/grids/c12_reasons.toml`, 210 runs; `tools/analysis/c12_reasons.py`): conflicts, time, time per conflict, and the lookahead's calls and cuts.
  - **Result (9 Nov), all 210 runs solved.** Medians over the seeds; "new / kept" with the share of seed pairs where new is lower and the Mann–Whitney p:

    | instance | µs per conflict: plain, kept, new | conflicts new / kept | time new / kept | conflicts new / plain | time new / plain |
    |---|---|---:|---:|---:|---:|
    | `gnp-d16_s9` | 333, 432, 334 | 1.34 (0.11, p 0.004) | 1.02 (p 0.68) | 1.50 | 1.49 |
    | `pm1s_80.1` | 380, 516, 417 | 1.15 (0.28, p 0.10) | 0.91 (p 1.0) | 1.26 | 1.35 |
    | `maxcut-reg3_s5` | 231, 289, 301 | 1.37 (0.13, p 0.006) | 1.36 (p 0.045) | 1.30 | 1.75 |
    | `maxcut-reg4_s10` | 215, 238, 250 | 1.48 (0.04, p 0.001) | 1.52 (p 0.002) | 0.60 | 0.70 |
    | `maxcut-reg4_s4` | 215, 233, 237 | 1.76 (0.03, p < 0.001) | 1.79 (p 0.001) | 0.68 | 0.74 |
    | `maxcut-reg4_s7` | 299, 304, 337 | 1.58 (0.00, p < 0.001) | 1.67 (p < 0.001) | 0.48 | 0.52 |
    | `p2500` | 174, 200, 192 | 2.63 (0.00, p < 0.001) | 2.67 (p < 0.001) | 1.52 | 1.81 |

    - The slowdown of C11 is gone where it was large: the time per conflict on `gnp-d16_s9` is back to the plain fork's (334 µs), and on `pm1s_80.1` it falls from 516 to 417 µs. On the Max-Cut graphs, with few stored clauses, it does not fall.
    - But the stored clauses were not redundant: without them every instance needs more conflicts, significantly on six of the seven (1.34–2.63 times). In time, the new reasons lose on the Max-Cut graphs and on `p2500` (1.36–2.67 times) and break even on `gnp-d16_s9` and `pm1s_80.1`. On 4-regular Max-Cut the constraints still beat the plain fork, but by far less (0.52–0.74 of the time, against 0.32–0.46 with kept reasons).
    - The reasoning that called them redundant looked only at the main propagation, where our check derives the same literals. MaxCDCL also propagates clauses elsewhere, where our constraints are never checked: in the lookahead, in the vivification of learned clauses, and in its probing and hardening routines. The stored clauses carried the constraints into all of these. The lookahead's counters (calls per conflict, share of calls that cut) do not differ between kept and new reasons, so they do not show which of these places matters.
- **What the stored clauses gave (the user's question, 9 Nov).** Before any decision about the switch, we must understand the loss. Read from the code and from the outputs of the measurement, without new runs:
  - Our check works in one direction only. It looks at C(ℓ_v) only once ℓ_v is false, and then forces terms or reports a conflict. A clause works in every direction: a stored clause (ℓ_v ∨ ¬a_1 ∨ … ∨ ¬a_{b+1}) also forces ℓ_v as soon as its terms are all true. Our check never forces ℓ_v. With the true terms over the bound and ℓ_v open, it waits until ℓ_v is set false, by a decision or a propagation, and then reports a conflict whose clause holds all the true terms. Example, 4-regular Max-Cut: the constraint of v says "v = 0 allows at most one neighbour at 0"; the clause (v ∨ u_1 ∨ u_2) forces v = 1 once u_1 = u_2 = 0, and our check does not. So settled detail 2 above was wrong for the main search too. The direction was left out in C04's first version without a reason.
  - On the Max-Cut graphs, the old version wrote out most of a constraint's possible clauses, several times over, and then the stored clauses did the work (C14 gives the sizes). Over a run it created about 1,850–2,400 clauses, for 660–780 possible ones. Our check forced only 1,800–2,300 literals in a whole run, against 44,000–101,000 in the new version (medians over the 10 seeds). On `gnp-d16_s9` the stored clauses are a sample: about 18,000 created, out of 41 million possible.
  - Both kinds of conflicts grow without the stored clauses (medians over the 10 seeds, kept → new). The lookahead's cuts: 14,276 → 22,518 on `maxcut-reg4_s4`, 7,870 → 9,975 on `gnp-d16_s9`. The propagation conflicts: 1,368 → 4,898 and 1,624 → 2,623. The first fits the lookahead, the second the missing direction; the counters cannot separate them.
  - Next steps, proposed and not yet discussed:
    1. A counter that leaves the search unchanged: in the new version, how many of our check's conflicts arise at the moment ℓ_v is set false with the true terms already over the bound, and how many of those come from a decision. These are the conflicts the missing direction would have turned into forced literals.
    2. The missing direction added to our check (the main search only).
    3. All clauses of each constraint written at the start, on the Max-Cut graphs: way (a) of C14. This reaches the lookahead and the other routines.
    - Comparing the new version, the new version with the direction, the written-out clauses and the kept ones separates the main search from the lookahead and the rest. The runs' design (instances, seeds, measures) goes to the user before anything runs.
  - **Decided with the user (9 Nov).** The missing direction is a defect, to be fixed in any case. First we see what it gives. Step 1 is dropped, since the fix's own counter shows how often the direction acts. C14's question for the large families, a counter in CNF or our own structure called by the lookahead, waits until then.
  - **Step 2, the design.**
    - Whenever a term of C(ℓ_v) becomes true while ℓ_v is open, the check recounts the true terms. If their weight exceeds the bound, it forces ℓ_v.
    - The reason is ℓ_v and the negations of true terms, taken by increasing level until their weight exceeds the bound. So ℓ_v gets the lowest level its causes allow. With equal weights, these are b + 1 terms.
    - The fix applies under `-acdc-fixed`. A switch, `-acdc-one-way` (name agreed with the user, 10 Nov), keeps the one-way check of C04's first version for the comparison.
    - The `c acdc-fixed` line counts these checks and the literals ℓ_v they force (`checks_pref`, `forced_pref`).
  - **Code (9 Nov)**, as designed (`pcCheckPref`; `maxacdc/FORK.md`). The exactness harness passes on both draws, seeds 1 and 2 (1,000 instances × 6 configurations each, including the two with `-acdc-one-way`).
  - **Quick check (9 Nov), one run per configuration with `-rnd-seed=1`, on the seven instances of the measurement.** It is a check, not a result: single seeds can mislead (C10).
    - With `-acdc-one-way`, the kept and the new reasons give exactly the conflicts and optima of C12's runs with seed 1. Every configuration finds the same optimum.
    - The direction acts often: 7,000–30,000 literals ℓ_v forced per run, about one per conflict or more. Our check's conflicts fall 3- to 20-fold (`gnp-d16_s9` 2,827 → 1,170, `maxcut-reg3_s5` 2,880 → 137).
    - Conflicts, new reasons, one way → both ways (kept reasons, one way, for comparison):

      | instance | one way | both ways | kept, one way | kept, both ways |
      |---|---:|---:|---:|---:|
      | `gnp-d16_s9` | 13,004 | 9,349 | 9,412 | 11,524 |
      | `pm1s_80.1` | 5,933 | 10,201 | 6,609 | 8,151 |
      | `maxcut-reg3_s5` | 67,843 | 38,847 | 44,467 | 55,107 |
      | `maxcut-reg4_s10` | 28,116 | 18,979 | 15,975 | 16,546 |
      | `maxcut-reg4_s4` | 27,378 | 24,829 | 12,581 | 20,326 |
      | `maxcut-reg4_s7` | 54,440 | 29,133 | 33,705 | 62,339 |
      | `p2500` | 14,341 | 3,941 | 6,922 | 4,699 |

    - In this seed, the direction alone reaches or beats the kept clauses on four instances and closes part of the gap on `maxcut-reg4_s10`. It does worse on `pm1s_80.1` and does not close the gap on `maxcut-reg4_s4`. Keeping the clauses as well as the direction does better than the direction alone on those two and on `maxcut-reg4_s10`, and worse on the other four.
    - CPU time: both ways with the new reasons is the fastest configuration on `gnp-d16_s9`, `maxcut-reg3_s5`, `maxcut-reg4_s7` and `p2500` (for example 6.6 s against 10.4 s kept and 17.1 s one way on `maxcut-reg4_s7`). It is level with kept on `maxcut-reg4_s10`, and slower on `pm1s_80.1` and `maxcut-reg4_s4`.
  - **The measurement, agreed with the user (10 Nov)** (`tools/grids/c12_directions.toml`, `tools/analysis/c12_directions.py`).
    - The first proposal (9 Nov) compared running times too, with five configurations run again in one session. The user's objection (10 Nov): the optimizations still on our list come before any comparison of running times. So the measure is the search: the number of conflicts.
    - Why conflicts. Each conflict is one backtrack of MaxCDCL's search, a lookahead cut or a propagation conflict, so the count measures the search, not the code. For a given seed it is deterministic: the quick check repeated C12's counts exactly, in another session. It does not depend on the machine's load or on how our check is coded, and the optimizations still to come will change the time per conflict.
    - Next to the conflicts, the counters that explain them (all deterministic): the lookahead's cuts and the propagation conflicts, our check's conflicts, the literals forced each way, and MaxCDCL's own count of the lookahead's work (`lk_ticks`). That count shows whether a configuration buys fewer conflicts with more lookahead work per conflict, as the kept clauses did (C11). The running time is recorded by the runner but not compared.
    - The seven instances of C12 and the seeds 1–10. Only the two new configurations run: new both ways (the fix) and kept both ways. The other three (plain, kept one way, new one way) have their counts from C12, since the counts are deterministic. That makes 140 runs, about 5 minutes with 4 jobs, with a 10-minute timeout as a guard.
    - The tests, on conflicts over the 10 seeds (Mann–Whitney, as in C12):
      - both ways against one way: what the direction gives;
      - both ways against kept one way: whether the direction closes C12's gap;
      - kept both ways against new both ways: what the stored clauses add on top of the direction (the lookahead and the rest).
  - **Result of step 2 (10 Nov)**, `results/c12_directions.csv`, all 140 runs solved, and all 350 runs of the five configurations agree on each optimum. Medians of the conflicts over the seeds 1–10, and the ratios with the Mann–Whitney p:

    | instance | plain | kept, one way | new, one way | new, both ways | kept, both ways | both / one way (new) | new both / kept one way | kept both / new both | new both / plain |
    |---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
    | `gnp-d16_s9` | 8,472 | 9,490 | 12,704 | 8,916 | 8,058 | 0.70 (p 0.001) | 0.94 (p 0.16) | 0.90 (p 0.47) | 1.05 (p 0.68) |
    | `maxcut-reg3_s5` | 48,317 | 45,676 | 62,701 | 45,878 | 47,853 | 0.73 (p 0.014) | 1.00 (p 0.57) | 1.04 (p 0.43) | 0.95 (p 0.97) |
    | `maxcut-reg4_s10` | 41,412 | 16,680 | 24,733 | 25,517 | 17,214 | 1.03 (p 0.85) | 1.53 (p 0.005) | 0.67 (p 0.054) | 0.62 (p 0.006) |
    | `maxcut-reg4_s4` | 40,246 | 15,626 | 27,500 | 23,486 | 17,534 | 0.85 (p 0.14) | 1.50 (p 0.004) | 0.75 (p 0.038) | 0.58 (p 0.002) |
    | `maxcut-reg4_s7` | 113,773 | 34,469 | 54,608 | 44,102 | 34,218 | 0.81 (p < 0.001) | 1.28 (p 0.12) | 0.78 (p 0.19) | 0.39 (p < 0.001) |
    | `p2500` | 12,334 | 7,124 | 18,748 | 6,556 | 4,910 | 0.35 (p < 0.001) | 0.92 (p 0.47) | 0.75 (p 0.006) | 0.53 (p 0.002) |
    | `pm1s_80.1` | 6,195 | 6,744 | 7,778 | 6,196 | 6,374 | 0.80 (p 0.045) | 0.92 (p 0.79) | 1.03 (p 0.62) | 1.00 (p 0.91) |

    - **What the direction gives.** Fewer conflicts on five instances (0.35–0.81, significant), and no significant change on two 4-regular graphs. It acts often: 4,400–44,000 literals ℓ_v forced per run (medians). Our check's conflicts fall 2- to 20-fold, and so do the propagation conflicts (`maxcut-reg4_s4` 4,898 → 2,762, `p2500` 3,981 → 1,651). The single seed of the quick check misled on `pm1s_80.1`: over 10 seeds the direction helps there too.
    - **Whether it closes C12's gap.** On `gnp-d16_s9`, `maxcut-reg3_s5`, `p2500` and `pm1s_80.1`, the new reasons with the direction match the kept clauses of before C12 (0.92–1.00, no significant difference). So there, what the stored clauses gave was the missing direction. On the 4-regular graphs a gap of 1.28–1.53 remains, significant on two of three.
    - **What the stored clauses add on top of the direction.** Nothing significant on `gnp-d16_s9`, `maxcut-reg3_s5` and `pm1s_80.1`. 0.67–0.78 on the 4-regular graphs (significant on `maxcut-reg4_s4`, p 0.054 on `maxcut-reg4_s10`) and 0.75 on `p2500` (p 0.006). There they reach a part of MaxCDCL that our check does not: the lookahead, the vivification or the probing. Which one is open. (Corrected 10 Nov: this line first said that on the 4-regular graphs the stored clauses are nearly the whole family. The database does not hold the family at every moment, but the counters show that a clause was present at about 95% of the check's events there: see the next bullets.)
    - **What the kept database holds (10 Nov, from the code; the user asked why one way and both ways should differ when the clauses are kept).** Our check recounts a constraint from its terms every time and never forgets it. The kept database does not hold the constraint, only some clauses of its family.
      - `pcNewClause` makes one clause per event (a forced term, a conflict, a forced ℓ_v), and `pcInit` makes none.
      - A new clause goes to `learnts_local`. It moves to the core or tier-2 list only if a later conflict analysis lowers its LBD (`updateClauseUse`). `reduceDB(learnts_local)` removes the lower half of the unlocked local clauses, ranked by the VSIDS activity of their variables. It runs at the start of each bound phase (`next_L_reduce = 0`), after each new solution, and every 15,000 sub-conflicts. One run of `maxcut-reg4_s10` has 7 phases and 14 improvements.
      - In `propagate()`, the watch loop of p runs before `pcPropagateLit(p)`. So a clause that is in the database always acts first, in every direction, and then the direction of our check does not matter. Every conflict our check reports, and every ℓ_v it forces, is therefore a moment at which no clause of the family covered the situation.
      - So kept one way and kept both ways differ exactly at the moments when a clause is missing. Where a family is small (6 clauses per vertex on the 4-regular graphs), a missing clause is made again at its next use, and the difference is small. Where it is large (`gnp-d16_s9`: tens of thousands of clauses per constraint; a run makes about 20,000 clauses, one per forced literal and conflict of the check), most situations have no clause. One way then finds the violation only as a conflict, once ℓ_v is set false, where both ways propagates ℓ_v.
      - The counters measure how often a clause is missing (from the runs of the measurement, no new runs). The check's forcing events per run, kept reasons against new reasons, both ways: 0.03–0.06 on the four Max-Cut graphs, 0.17–0.23 on `p2500` and `pm1s_80.1`, 0.57 on `gnp-d16_s9`. So on the Max-Cut graphs a clause was present at about 95% of the moments, and kept both ways against kept one way is 0.99–1.12 there (p 0.79, 0.35, 0.014, 0.85); the one significant case, `maxcut-reg4_s4` (1.12, p 0.014), goes against the direction: one comparison in seven, not unusual without an effect, but a small real effect is not excluded. On `gnp-d16_s9` and `p2500`, kept both ways needs 0.85 (p 0.16) and 0.69 (p < 0.001) of kept one way. The table is in `notes/results.md`, C12.
    - **Against the plain fork.** With the direction, the constraints no longer cost conflicts on dense G(n, p): 1.05 on `gnp-d16_s9`, against 1.50 one way (the C04 pilot's loss on degree 16 was 1.48). They are level on `maxcut-reg3_s5` and `pm1s_80.1`, and save conflicts on the 4-regular graphs (0.39–0.62) and on `p2500` (0.53). With the kept clauses too: 0.30–0.44 and 0.40.
    - **The costs, as diagnostics.**
      - Our checks rise from 4–9 to 11–34 per conflict, a few hundred term reads per conflict.
      - The lookahead's work per conflict (`lk_ticks`) with the new reasons both ways stays near the plain fork's: 8–23 thousand against 12–38 thousand.
      - With the kept clauses it is 3.2 times the plain fork's on `gnp-d16_s9` (54 against 17 thousand), the slowdown of C11.
- The measurement, to be discussed with the user first: the three instances of C11 with 10 seeds each, for the plain fork, the old and the new reasons; conflicts, time and time per conflict, and a profile of the parts.
- Not part of this ticket: whether the constraints should act inside the lookahead (question (B)). That is a further optimization, not part of the slowdown, and is parked as ticket C13 (the user, 8 Nov). With the fix, the lookahead loses the accidental effect of the stored clauses, which the measurement may show.
- Done when the fix passes the exactness harness on both draws, the measurement is in `notes/results.md`, and the lookahead's extra time on `gnp-d16_s9` is gone or explained.
- **Closed (10 Nov).** All three met: the harness passes on both draws (the runs of 9 Nov, repeated on 10 Nov with 300 instances, seed 1, 6 configurations: 0 failures), the results are in `notes/results.md` (C12), and the time per conflict on `gnp-d16_s9` is the plain fork's again (334 against 333 µs). What the stored clauses still add on the 4-regular graphs and on `p2500` goes to C14 and C13.

**C13 The constraints in the lookahead's bound (discuss first; parked 8 Nov).** An optimization, not a fix; it comes after C12.
- What the lookahead does (read from MaxCDCL's code, 8 Nov). At a node, after the real propagation, it computes a bound by a what-if calculation. It assumes the free soft clauses satisfied, one at a time, and propagates under these assumptions with its own propagation (`propagateForLK`). When the assumptions contradict each other, the soft clauses involved cannot all be satisfied together; it sets them aside and continues with the rest. The number of such disjoint groups is the bound, and at the end all assumptions and what they forced are undone. If the soft clauses already falsified plus the bound reach the incumbent's cost, the node is cut.
- Today our constraints take no part in it: they act only in the real propagation (`lPropagate`). Until C12, the stored reason clauses reached the lookahead by accident.
- The idea: let our constraints act under the lookahead's assumptions too. Example: at a node with v = 0, where C(ℓ_v) allows at most one of a and b, the soft clauses (a) and (b) form a group only with the constraint: assuming (a) forces b = 0, which contradicts (b). More groups give a tighter bound, which cuts more nodes. Valid in the default design: the bound then holds for the assignments that satisfy the constraints, and these keep an optimum.
- The costs. The lookahead sets 2,500–8,000 literals per conflict (averaged over a run), and on our instances a literal is a term of up to 17 constraints, so the constraints would be looked at far more often than in the real propagation (4–9 checks per conflict). A recount at every check is then too slow: the constraints need running counts, updated and undone along with the lookahead's own trail. And when a group is found with the help of a constraint, the lookahead's analysis of it (`lookbackResetTrail`) needs the causes of the literals the constraint forced, as the conflict analysis does.
- Part 1's T21 had the same idea for AccuSolver, among other candidates ("simulated unit propagation that respects the constraints").
- Its measurement compares the bound and the cut nodes, not only the time.
- A remark for choosing the next ticket (8 Nov): C12 removes the stored clauses' accidental help to the lookahead. If C12's measurement shows more conflicts, that help mattered, and this ticket becomes more pressing.
- (9 Nov) C14's ways (a) and (b) would bring the constraints into the lookahead without changing its code; this ticket is way (c) for the lookahead.
- (10 Nov, from the code) Who reads what. Our check runs only inside `lPropagate()` (`pcArmed`, false everywhere else). Other places propagate over the clauses only, and none of them calls our check:
  - The lookahead (`propagateForLK`): its own loop over the shared watch lists, at nearly every node. So it reads the kept clauses, and it is where the cuts arise.
  - `simplifyAll`, every 1,000 sub-conflicts and then at growing intervals, at level 0: failed-literal probing (`failedLiteralDetection`) and the vivification of the core and tier-2 learnt clauses. The call for the local list is commented out, so kept clauses, which start in the local list, are vivified only after a promotion.
  - `findConflictSoftLits` (`getSoftLitIncompatibilities`, with `simplePropagate`), which prepares the soft-literal incompatibilities for the bound.
  So what the kept clauses give beyond the real propagation can come only from these. By frequency the lookahead is the main suspect and probing the second; vivification is hardly a candidate. There is no switch to turn probing or vivification off, so a measurement cannot separate them without code.
- A lookahead that uses our check needs the check in both directions, or it repeats C12's defect there.
- (10 Nov) Agreed with the user: this ticket is the large-family side of C14's rule (the representation follows the size of the family). Its measurement can use `p2500`.

**C14 The constraints as clauses (the user's idea, 9 Nov; discuss first).**
- The question (the user): the reason clauses of our constraints have a special shape and overlap heavily. Can they be written as CNF clauses, with a supporting structure that is fast to process?
- The shape. With equal weights, every reason or conflict clause of C(ℓ_v) is ℓ_v plus the negations of b + 1 of its terms, where b is the bound. On Max-Cut every weight is 2, so b halves. So one constraint stands for a fixed family of C(|T|, b + 1) clauses, and the stored clauses are pieces of it. The sizes, from `-acdc-dump`, summed over the constraints (with equal weights; 16 constraints of `p2500` have unequal weights and are left out):

  | instance | soft clauses | terms per constraint (median) | bound (median) | clauses in the families | their average length | counter variables, Σ \|T\|·(b + 1) |
  |---|---:|---:|---:|---:|---:|---:|
  | `maxcut-reg3_s5` | 660 | 3 | 1 | 660 | 3 | 1,320 |
  | `maxcut-reg4_s4` | 520 | 4 | 1 | 780 | 3 | 1,040 |
  | `pm1s_80.1` | 632 | 8 | 3 | 34,060 | 8.0 | 2,940 |
  | `p2500` | 500 | 10 | 3 | 38,028 | 6.5 | 3,151 |
  | `gnp-d16_s9` | 516 | 17 | 6 | 40.7 million | 12.4 | 7,518 |

- Three ways to give MaxCDCL a constraint:
  - (a) The whole family as ordinary clauses, written at the start. Where it is small, as on Max-Cut, this is the cheapest and the most complete way: every part of MaxCDCL sees the constraint in every direction, and nothing is freed. The old version of C12 was not this: its clauses were made one at a time and about half of them were deleted at each clean-up (C12, "What the kept database holds").
  - (b) A counter in CNF: auxiliary variables "at least j of the first i terms are true", with clauses of two or three literals, about |T|·(b + 1) variables per constraint and twice as many clauses. A reason then runs through the counter's short clauses, which all reasons of the constraint share, instead of listing b + 1 terms. MaxCDCL does this for its own cardinality constraint, the bound on the falsified soft clauses (`core/Sinz.cc`, the sequential counter of Sinz, CP 2005). It creates the counter variables at the root, writes a clause only when it would propagate, and keeps the clauses until the bound changes. It is disabled above 200 soft clauses or when n·k > 10,000, so it was inactive in all runs of C12 (`dynVars` 0).
  - (c) The constraint as our own structure, as now, called from every place that propagates: the main search (done, one direction only, see C12), the lookahead (C13), and the vivification and probing (not done).
- The literature calls this choice "encode or propagate". An example is Abío and Stuckey, Conflict directed lazy decomposition (CP 2012): they start with a propagator and replace a constraint by its encoding once it takes part in many conflicts.
- First thoughts, to be discussed:
  - (a) where the family is small, (b) or (c) where it is large. The choice can be made per constraint by the family's size. On Max-Cut the family is smaller than its counter.
  - Risks of (b): the lookahead propagates the counter variables too, which makes each of its propagations longer (C11's cost in another form). The analysis learns clauses over counter variables, which can help or hurt. MaxCDCL branches on them unless they are excluded from decisions.
  - A structure of our own that MaxCDCL's routines do not read is way (c); to reach them without changing their code it must be clauses, (a) or (b).
- **Decided with the user (10 Nov): the representation follows the size of the family.**
  - Where a constraint's family is small, write it as permanent clauses, way (a). Where it is large, keep our own structure, way (c), and make it reach the routines that matter, the lookahead first (C13: both directions, running counts). The counter variant (b) stays parked (the user, 9 Nov).
  - Recorded per constraint, not per instance, because the cost of a family is local: an instance with a few hubs then gets clauses for most constraints and our structure for the hubs. To confirm with the user.
  - Why: see C12, "What the kept database holds", and C13, "Who reads what". The kept reason clauses are a partial subset of the family that MaxCDCL deletes at its clean-ups, so they reach the routines that read clauses only by accident. A permanent family has that reach completely. Our own structure is complete too, where the family is too big to write down.
  - The data cannot fix the threshold. The five instances of the table above fall into two groups, 660–780 clauses of three literals (the regular graphs) and 34,060 up to 40.7 million (the rest), and none lies between. So the threshold is the result of step 4 below, not a constant to choose now.
  - Order (agreed with the user, 10 Nov; C12 is closed and committed): the user asked to see the results of way (a) first, so the count of family sizes moves behind it.
    1. Way (a) as a switch for the small side: the family of every small constraint is written at the start as permanent clauses (original clauses, never deleted), and our check skips that constraint. To settle first: how the clauses enter, before or after MaxCDCL's elimination (`pcGone` handles it today). Gate: the exactness harness on both draws. Measure as in C12, on 10 seeds, conflicts first. The question: does it reach the conflicts of the kept clauses on the 4-regular graphs (0.30–0.44 of the plain fork), or go below? If it does not, the kept clauses gained something other than their reach, and C13's reasons change.
    2. The family sizes of all the instances in our datasets, from `-acdc-dump` (a count, not a search): which instances are small, and does any lie between the two groups?
    3. The large side: C13. `p2500` can serve for its measurement, since the kept clauses still add 0.75 there (C12).
    4. The threshold: a sweep over regular Max-Cut graphs of degree 3 to about 8, to see where (a) stops paying (conflicts against the lookahead's work per conflict).

## Part 1: AccuSolver, the DPLL prototype (2–5 Nov)

The sections below are part 1. On 5 Nov, part 2 superseded its open tickets, except T20, whose baselines and runs serve MaxACDC too.

## Decisions

- **Focus.** The pruning constraints, and evidence that they are useful. Component decomposition, caching and clause learning are secondary, and they stay off in the first experiments so that the constraints are the only difference between runs.
- **Language.**
  - The solver is C++20, built with CMake.
  - Tooling is Python: generators, brute force, the experiment runner and analysis.
- **Search.** Iterative, with an explicit trail and decision levels, so that backjumping or learning can be added later.
- **Scope.**
  - General weighted partial Max-SAT in WCNF, with clauses of any length and hard clauses.
  - Max-Cut is read as weighted Max 2-SAT, using the encoding in `data/README.md`.
- **Baselines.**
  - Our own solver with the constraints switched off (the ablation).
  - MaxCDCL (`github.com/zjl9959/enMaxCDCL_CP26`, MIT) and the MaxSAT Evaluation 2024 exact solvers.
  - Porting the constraints into MaxCDCL comes later, and only if they prove useful.

## Conventions

- **Names.**
  - The score is the satisfied soft weight.
  - UB means "at most UB is satisfiable below this node". LB is the score of the incumbent. A node is pruned when UB ≤ LB.
  - The MaxSAT Evaluation "cost" is the falsified soft weight. It appears only in the output.
  - The slack of a constraint is the current value of its right-hand side.
- **Switches.** Every feature has a command-line switch. The defaults give the plain baseline.
- **Exactness gate.** A ticket closes only when the harness of T04 passes for every switch combination the ticket touches.
- **Benchmarks.** Run only Release builds, and check the build type first.
- **Downloads.** Ask before each download, giving the file name, source and size. Data goes into the ignored subfolders of `data/`.
- **Git.**
  - All work stays on the local branch `solver`. Never push.
  - When a ticket closes, update its status here and commit locally with the message `Tnn: <title>`.

## Status

Status: open, in progress, closed, or superseded (by part 2, on 5 Nov). "Discuss" means the design is not settled yet, so we talk before coding.

| ID | Title | Status | Depends on | Discuss |
|---|---|---|---|---|
| T01 | Build skeleton | closed | – | |
| T02 | Instance reader and solution output | closed | T01 | |
| T03 | Python generators, brute force and checker | closed | – | |
| T04 | Exactness harness | closed | T02, T03 | |
| T05 | Core state: clauses, counters, trail | closed | T02 | |
| T06 | Iterative branch and bound with the trivial UB | closed | T05 | |
| T07 | Initial incumbent by local search | closed | T06 | |
| T08 | UB: unit cancellation and inconsistent subsets | closed | T06 | done |
| T09 | Branching heuristics | superseded | T06 | yes |
| T10 | Statistics and machine-readable output | closed | T06 | |
| T22 | Hardening by the bound | superseded | T08 | |
| T23 | Choosing the variables for failed literals | superseded | T08 | |
| T24 | Linear-time 2-SAT test in the UB | superseded | T08 | yes |
| T11 | Constraint store with counters | closed | T05 | |
| T12 | C(v) on the nonpreferred branch | closed | T11 | done |
| T13 | Constraint propagation | closed | T12 | |
| T14 | Running sum check | closed | T12 | |
| T15 | Partial constraints and orientation modes | superseded | T13 | yes |
| T25 | When to add C(v) | superseded | T12, T18 | yes |
| T16 | Experiment runner | closed | T10 | |
| T17 | Benchmark sets | closed | T03 | done |
| T18 | Ablation study 1 | closed | T14, T16, T17 | |
| T19 | Strength of C(v) on application instances | superseded | T03 | yes |
| T20 | External baselines | in progress | T16, T17 | |
| T21 | UB from the pruning constraints | superseded | T08, T13, T14 | yes |

Order of work (3 Nov): the basics come first, in this order: T10, T11–T14, then T16–T18. The more advanced tickets come later: T09, T15, T19–T23. T14 went before T13, to test the sum of the constraints, the mechanism of the paper's dense case, first.

## Milestone 0: foundations

**T01 Build skeleton.**
- Create the CMake project in `solver/` with this layout:
  - `src/`: the solver;
  - `tests/`: C++ unit tests;
  - `tools/`: Python;
  - `results/`: small CSV summaries.
- The Release build uses `-O3 -DNDEBUG`. The Debug build adds AddressSanitizer, UndefinedBehaviorSanitizer and invariant checks.
- Git ignores the build folders.
- Done when both builds compile cleanly on this Mac, and `accusolver --version` and `accusolver --help` work.

**T02 Instance reader and solution output.**
- Read:
  - WCNF in both formats: the 2022+ format with `h` lines, and the old `p wcnf n m top` header;
  - plain CNF, where every clause is soft with weight 1;
  - Max-Cut edge lists, via the encoding in `data/README.md`.
- Normalize clauses: drop tautologies, merge repeated literals, and turn empty soft clauses into a constant.
- Print the result in the MaxSAT Evaluation format (`o`, `s` and `v` lines), plus our score.
- Done when the unit tests on hand-written files pass, including weights, hard clauses and both WCNF formats.

**T03 Python generators, brute force and checker.**
- `tools/gen.py` generates:
  - random weighted partial Max-k-SAT with mixed lengths;
  - the paper's classes (reuse `make_instance` from `scripts/verify_dense_max2sat_random_models.py`);
  - Max-Cut on random, regular and block-model graphs.
- `tools/brute.py` computes the exact optimum by enumeration, up to n ≈ 22.
- `tools/check.py` verifies a claimed assignment and its score.
- Done when generation is deterministic for a given seed and brute force matches hand-computed cases.

**T04 Exactness harness.**
- `tools/fuzz.py` runs `accusolver` on many small random instances under a list of switch configurations. Each instance has n ≤ 20, clause lengths 1–4, weights and hard clauses.
- For each run it compares the optimum with brute force and verifies the returned assignment.
- It shrinks each failing instance and saves it to `tests/regressions/`.
- Done when the harness runs end to end. From then on it gates every ticket.

## Milestone 1: baseline branch and bound

**T05 Core state.**
- Store literals, clauses and occurrence lists in flat arrays.
- Each clause keeps counters of its true and false literals.
- Keep the score bookkeeping: satisfied, falsified and open soft weight.
- The trail carries decision levels. Assign and undo cost O(occurrences).
- Done when a randomized assign/undo test restores the exact initial state, and the Debug invariants hold.

**T06 Iterative branch and bound with the trivial UB.**
- Run the search from an explicit decision stack, with chronological backtracking.
- Hard clauses are unit-propagated through the clause counters. A falsified hard clause prunes the node.
- The trivial UB is satisfied plus open soft weight. Prune when UB ≤ LB.
- At a leaf, update the incumbent.
- Done when T04 passes and the node counts are printed.

**T07 Initial incumbent by local search.**
- Before branching, run one-flip local search with restarts. Its score becomes the first LB. Switch `--ls`.
- Done when T04 passes and the gap between this LB and the optimum is logged.

**T08 UB: unit cancellation and inconsistent subsets (discussed on 2 Nov).**
- First read the bounding sections of the MaxCDCL paper (CP 2021) and of the CP 2026 bound paper.
- At the root, run the paper's Preprocess, Lemmas 2.1 and 2.2: it is score-preserving up to a recorded constant.
- At every node, always on: unit clause cancellation (Lemma 2.1).
  - For each literal, keep the weight of the open soft clauses whose only open literal it is. Each clause keeps the sum of its open literal codes, which names that literal.
  - Each unassigned variable y loses at least min(u⁺(y), u⁻(y)), so UB −= Σ_y min(u⁺, u⁻). This costs O(1) per counter update.
  - C(v) reuses these unit weights (T12).
- A switch adds disjoint inconsistent subsets found by simulated unit propagation on the units left after cancellation.
  - Weights are split: a subset lowers the UB by its smallest weight, and the rest stays available.
  - The search stops as soon as UB ≤ LB.
  - A gap gate decides whether to run it at all.
- A further switch adds failed literals, which find subsets without units.
- Done when T04 passes, with nodes and time compared with T06 and T07.

**T09 Branching heuristics (discuss first).**
- Variable choice: weighted occurrences, a MaxSatz-style score, or Jeroslow–Wang.
- Value choice: done in T12 (`--value=jw`, the literal with the larger J). Further value rules become further values of that switch.
- Every choice gets a switch.
- Done when T04 passes for each switch.

**T10 Statistics and machine-readable output.**
- Count nodes, prunes by reason (UB, constraint conflict, sum check), forced literals, time and maximum depth.
- Measure the time spent in the UB computation and in propagation, because a stronger UB pays only if it saves more time than it costs.
- Track the progress metric: each closed subtree with k open variables adds 2^k.
- Print one JSON line per run, with the git commit and the build type.
- Done when the runner of T16 parses the output. Until T16 exists, `tools/tests/check_stats_line.py` parses the line and checks its fields in ctest.

**T22 Hardening by the bound.**
- Suppose a soft clause outside the inconsistent subsets found at a node has residual weight at least UB − LB. Falsifying it would bring the UB down to LB, so it must be satisfied below the node. Treat it as hard there and propagate it.
- This is MaxCDCL's hardening (CP 2021, Section 4.3). Without it, their solver solved 664 instances instead of 734 out of 1000.
- Behind a switch.
- Done when T04 passes, with nodes and time compared with T08.

**T23 Choosing the variables for failed literals.**
- Now `--ub=failed` tests every free variable in index order.
- Exact filter: test x only if both x and ¬x occur in active clauses that have exactly two open literals and no true literal. Otherwise one of the two values forces nothing and cannot lead to a conflict. So the filter finds the same subsets with fewer tests.
- Orders, each behind a switch:
  - most such two-literal occurrences first;
  - the variables of the subsets found at the parent node first, as MaxCDCL orders its lookahead;
  - after T13, the variables of tight constraints first.
- Optionally, a budget of K tested variables per node.
- Done when T04 passes, the filter leaves every node count unchanged, and the orders are compared by nodes and time on the T17 sets.

**T24 Linear-time 2-SAT test in the UB (discuss first).**
- Raised on 4 Nov. On Max 2-SAT every open clause at a node has one or two open literals. So whether the clauses not yet used by a subset are satisfiable is a 2-SAT question, and the simulated unit propagation and failed literals of T08 decide it.
- The failed-literal pass branches one level deep on every free variable and keeps neither value, so it costs O(n·m) per node. 2-SAT takes O(n + m):
  - strongly connected components of the implication graph (Aspvall, Plass and Tarjan, 1979), with a unit (l) as the edge ¬l → l;
  - or Even, Itai and Shamir (1976), who keep the value that does not conflict and run both propagations in lockstep.
- The components also give the subsets. If x and ¬x lie in one component, the clauses on the paths x ⇝ ¬x and ¬x ⇝ x are inconsistent, and every minimal inconsistent set of a 2-CNF has this form.
- Questions:
  - What share of the UB time do the probes take? Split the T18 profile by stage, on the dense and the sparse sets.
  - Does a linear test give as large a bound? The bound depends on which disjoint subsets are taken. The code takes them greedily, and short paths use up fewer clauses.
  - Clauses with three or more open literals (Borchers Max-3-SAT, application sets) still need propagation.
  - On 2-clauses, the filter and orders of T23 would become moot.
- A graph computation assigns nothing in the search state, so the counter updates that the profile found in the probes would not arise.
- Done when a note in `notes/results.md` has the measurements and we have decided whether to build it. No code before that.

## Milestone 2: pruning constraints

**T11 Constraint store with counters.**
- A constraint has the form Σ wᵢ·termᵢ ≤ s. Each term is a literal, [D false] or [E true].
- Each constraint keeps counters: its slack and its open weight.
- Constraints sit on a stack tied to decision levels, so backtracking removes them.
- Clauses and constraints are linked through arrays. No watched literals, no hash maps.
- Done when, after random assign/undo sequences, the counters equal a recomputation from scratch.

**T12 C(v) on the nonpreferred branch (settled 3 Nov).**
- The value tried first is the preferred one.
  - `--value=jw` takes the literal with the larger weighted Jeroslow–Wang score J(ℓ) = Σ w·2^−(unassigned literals), summed over the open soft clauses that contain ℓ. Ties go to v = 1.
  - The default `--value=false` keeps the old order. The variable order stays the index order until T09.
- `--prune` adds C(v) on entering the second branch. Let ℓ_v be the preferred literal, as in the paper. C(v) is built from the residual formula at the node, in the weighted form for any clause length (design notes, Section 1):
  Σ w·[D false] over the open soft clauses (ℓ_v ∨ D) + Σ w·[E true] over the open soft clauses (¬ℓ_v ∨ E) ≤ (weight of the open soft clauses with ¬ℓ_v) − (weight of the soft units on ℓ_v) − 1.
  - The soft units on ℓ_v are the unit weights of T08; they move to the right-hand side. Units on ¬ℓ_v get no term.
  - The constraint is strict, so ties go to the preferred branch.
- C(v) is not added in two cases:
  - an open hard clause contains ¬ℓ_v. Flipping v could then falsify it, and the dominance argument fails (see T15);
  - its terms cannot exceed the right-hand side, so no completion violates it.
- A node that violates a constraint is pruned and counted as `prunes_constraint`. Propagation is T13.
- Soundness with per-node preferences: the first optimal assignment in depth-first order, with the preferred branches first, survives every constraint on its path.
- Done when T04 passes with weights and hard clauses, with node counts compared with Milestone 1 on random Max 2-SAT.
- Closed 3 Nov. The fuzz gate passes with six new configurations (2000 × 14 on Release, 500 × 14 on Debug). The node counts are in `notes/results.md`.

**T13 Constraint propagation.**
- Slack below 0 is a conflict.
- At slack 0, force the open terms false. A literal term becomes a forced literal, a D-term becomes a hard clause, and the literals of an E-term are forced false.
- Exclude any value that would trigger more weight than the slack allows.
- Deactivate a constraint once its slack reaches its open weight.
- Done when T04 passes and the statistics count forced literals and constraint conflicts.
- As built (switch `--propagate`, used with `--prune`):
  - Setting a literal x true makes some open terms true at once: the E-terms whose clause contains x, and the D-terms whose clause has ¬x as its last unassigned literal. If their weight exceeds the slack, ¬x is forced. At slack 0 this forces every literal term false, and a D-term acts as a hard clause: its last literal is forced.
  - A constraint is scanned only after its slack falls or a D-term's clause gets down to one unassigned literal. It must also have a slack below both its open weight and the most weight one literal can make true in it, which is fixed when the constraint is added. So a constraint whose slack reaches its open weight is not scanned again on that path. Its feeds stay in place.
  - The search alternates hard-clause propagation and constraint propagation until nothing changes. C(v) is now added after the branch literal is set.
  - The statistics count `forced_constraint`. Conflicts show up as `prunes_constraint`.
- Closed 3 Nov. The fuzz gate passes with four new configurations (2000 × 21 on Release, 500 × 21 on Debug). Results are in `notes/results.md`.

**T14 Running sum check.**
- Keep the total slack S and P = Σₓ min(weight of open terms x, weight of open terms ¬x), both in O(1) per event. Prune when S − P < 0. Switch `--sum-check`, used with `--prune`.
- The sum covers the constraints whose slack is below their open weight. The others can never be violated, and they could only weaken the sum. A constraint that enters or leaves the sum costs O(its terms), at most once per path.
- Only terms that equal a literal enter P. A term equals a literal when its clause has exactly one more unassigned literal where C(v) is added. Longer terms count only through S.
- Done when T04 passes and a unit test refutes x+y+z ≤ 1 together with ¬x+¬y+¬z ≤ 1 at the root.
- Closed 3 Nov. The fuzz gate passes with three new configurations (2000 × 17 on Release, 500 × 17 on Debug). Results are in `notes/results.md`.

**T15 Partial constraints and orientation modes (discuss first).**
- Dropping terms: drop long D-terms, and keep only a subset of the literals of each E-term. Both have parameters.
- Orientation modes: the preferred value chosen per node (the default), or a fixed global orientation π, which later learning will need.
- Hard clauses. T12 skips C(v) when an open hard clause contains the nonpreferred literal ¬ℓ_v (Lemma 2.4′ in the design notes, Section 1). Two ways to keep the constraint:
  - choose ℓ_v so that no open hard clause contains ¬ℓ_v;
  - add, for each such hard clause (¬ℓ_v ∨ R), the term [R true] with a weight M ≥ (term weight) − (right-hand side), and raise the right-hand side by M per clause. The constraint then acts only on the completions in which the flip keeps every hard clause satisfied.
- Every option gets a switch.
- Done when T04 passes for all combinations.

**T25 When to add C(v) (discuss first).**
- Raised on 4 Nov. In T18, C(v) made a node 10–17% more expensive in cycles on the three dense instances profiled, with C(v) alone, mostly through counter updates in the failed-literal probes. On the dense sets (effective degree 16 or more) it cut at most 2.8% of the leaves, except on random_support (9.2%). With effective degree at most 10, failed-full was better than failed on 245 instances and worse on 33; from 16 on, it was better on 21 and worse on 220.
- So the search should add C(v) only where it is likely to act. Leaving a constraint out never costs exactness, since a constraint only prunes. T12 already skips a C(v) that no completion can violate.
- **First filter (agreed 5 Nov).** Build C(v) only after unit propagation and the other simplifications in its branch have run. Add it only if the branch does not already imply it, since an implied constraint never prunes. Exact implication is a satisfiability question, so the filter uses cheap sufficient tests:
  - the values fixed by propagation already satisfy C(v) for every completion (T12's test, applied after propagation);
  - a single clause of the branch implies C(v);
  - possibly one propagation probe: assume that C(v) is violated and propagate. A conflict means that C(v) is implied.
- *Example of the filter:* a one-hot group a, b, c with the hard clauses (a ∨ b ∨ c), (¬a ∨ ¬b), (¬a ∨ ¬c), (¬b ∨ ¬c), and C(v) with the hard term of Lemma 2.4′ (T15).
  - If ℓ_a = ¬a, the constraint of a restricts the branch a = 1. Propagation sets b = c = 0 there, so the rest (b ∨ c) of the blocking clause (a ∨ b ∨ c) is false, and the constraint holds for every completion.
  - If ℓ_a = a, it restricts the branch a = 0. There the clause (b ∨ c) implies its hard part.
  - Either way, it never prunes.
- After the first filter, the test has to predict whether C(v) will prune or force anything below its node. It prunes only once its true terms outweigh its slack, and a term comes true only when a variable of its clause is assigned, by a branch or by propagation. That depends on:
  - the constraint: its number of terms, its slack and its term weights, for example the fewest of its heaviest terms that outweigh the slack;
  - its literals: if many of its terms are on infrequent variables, the search is less likely to branch on them. The index order ignores frequency, but the rules of T09 would not;
  - the depth of the search below the node, which the UB decides. Under unit cancellation, C(v) cut 20–56% of the leaves on most dense sets, and under failed literals 0.2–2.8% (T18 stage 2).
- Evidence so far, per instance at the root. Each number is the probability that, of a random pair of instances on which C(v) does worse and better, the worse one has the larger value:
  - the effective degree 0.92, and the number of heaviest neighbors that carry half of v's weight 0.92 (T18);
  - the effective degree divided by the number of variables with a neighbor 0.93 (4 Nov). In the T17 sets the dense instances are also the small ones (rank correlation −0.53 between n and the effective degree), so the absolute and the relative size cannot be told apart. Within Borchers 3-SAT (effective degree 20–28), failed-full is worse on all 9 instances with n = 50 or 100 and better on both with n = 150 (effective degree alone 0.69, divided by n 1.00).
- Investigation, without changing the search:
  - log every C(v). At its creation: the number of terms, the slack, the open weight and the term weights, the depth and the number of free variables, and for its variables their occurrences, weight and position in the branching order. As the outcome: whether it ever pruned or forced, and how far below its node;
  - compare these features as predictors of the outcome, alone and combined, per set and over all sets;
  - add test sets with one degree at several sizes, to separate the absolute from the relative size: generated gnp instances, for example d10, d16 and d20 at n = 60, 120 and 240;
  - repeat under both UB modes and, once T09 exists, under each branching rule, since the outcome depends on both;
  - measure what a useless C(v) costs. If the probes stop updating the constraints (the first remedy in the T18 profile), the cost falls to the creation and the updates on the search path, at most 0.7 µs per node in the profile, and a test may not be worth it. With the design in T21, the probes evaluate the constraints once per probe that ends without a clause conflict.
- Candidate tests, to be compared:
  - per instance: a threshold on the effective degree;
  - per node: the effective degree of v in the residual formula, or the size of C(v) relative to the free variables;
  - per constraint: the fewest heaviest terms that outweigh the slack, against the depth the search typically reaches below a node;
  - by its literals: the share of the term weight on variables that the branching order reaches late;
  - adaptive: stop adding C(v) once the constraints added so far in the run have rarely acted.
- One part is exact. A constraint whose slack reaches its open weight can no longer act on that path, but its feeds stay in place (T13), so its counters are still updated. Detaching them until backtracking loses no pruning.
- Done when a note in `notes/results.md` has the measurements and we have chosen a test. No change to the search before that. The chosen test then gets a switch, and T04 must pass.

## Milestone 3: evidence

**T16 Experiment runner.**
- `tools/run.py` runs configurations × instance sets × seeds, with timeouts.
- It collects the JSON lines into CSV files in `results/`, recording the commit, the build type and the machine.
- Done when a small grid runs end to end.
- Closed 3 Nov. Grids are TOML files in `tools/grids/`, with configurations, instance sets (glob patterns with extra switches), seeds for the configurations with `--ls`, a timeout and optional known optima.
  - Rows carry every field of the `c stats` line. The raw output stays in the ignored `results/raw/`.
  - Each instance's cost is checked across all configurations and against the known optima.
  - The summary gives solved runs, timeouts, PAR-2, and nodes and time on the instances that every configuration solved.
  - `tools/grids/smoke.toml` runs in ctest (`tools_run_smoke`).

**T17 Benchmark sets (discuss first; ask before downloading).**
- Downloads: step 1 of the order in `data/README.md`: Biq Mac (9.6 MB), Gset (10.6 MB), Borchers–Furman, and the MaxSAT Lib family `maxcut` (0.8 MB).
- Generated families with fixed seeds:
  - random Max 2-SAT at several densities;
  - the paper's classes;
  - Max-Cut on regular graphs and block models.
- Keep a list with checksums and known optima.
- Done when the sets are in place and the known optima are confirmed on the small instances.
- Closed 3 Nov. The downloads were approved and Gset was skipped: its graphs are far beyond exact search, and most of its values are unproven. `data/README.md`, Section 5, has the details.
  - `data/fetch.sh` downloads and checks, `data/prepare.sh` converts and generates, and `data/manifest.py` writes `data/sets.csv`: 560 instances in 20 sets, with SHA-256 sums.
  - The 178 Biq Mac optima come from `biqmaclib.pdf`. The weighted Borchers files needed a header fix.
  - The 10 generated families have 10 seeds each, and their sizes were calibrated on the failed-literal baseline.
  - `tools/grids/t17_confirm.toml` confirms the known optima of the 16 Biq Mac instances that AccuSolver solves quickly (`results/t17_confirm.csv`).

**T18 Ablation study 1.**
- Compare four configurations with the same branching:
  - the baseline of Milestone 1;
  - with C(v);
  - with propagation added;
  - with the sum check added.
- Measure nodes and time on the T17 sets.
- Also choose the default UB mode (units, subsets or failed) on these sets. Until then the default stays units.
- Done when there is a results table and a short note in `notes/results.md`.
- Closed 4 Nov. Failed literals are now the default UB. `notes/results.md` has the tables and the note.
  - Stage 1 ran failed literals with and without all the constraints on the 560 instances. Stage 2 ran the ticket's configurations with unit cancellation and with failed literals, and subsets alone, on the 216 instances solved in stage 1. The grids are `tools/grids/t18_stage1.toml` and `t18_stage2.toml`, the data `results/t18_stage1.csv` and `t18_stage2.csv`.
  - Every configuration used `--ls --value=jw` and index order, since T09 is open.
  - The best configuration is failed literals with C(v) and propagation: 215 of the 216 instances, at half the PAR-2 of failed literals alone. With failed literals the sum check adds almost nothing. On the dense sets (the paper's classes and the dense Max-Cut sets) the constraints prune at most 1% of the leaves, while the UB takes 11–27% more time per node: the failed-literal probes also update the constraint counters.
  - AccuSolver got `--time-limit=S`: it stops with status UNKNOWN and still reports its statistics and the best cost. `tools/run.py` passes the grid's timeout to it, kills a run only 10 s later, and got `--solved-in CSV`. `tools/fuzz_configs.txt` now names `--ub=units`.
  - Added after closing: the structure analysis and the profile in `notes/results.md`, and the scripts behind them in `tools/analysis/`.

**T19 Strength of C(v) on application instances (discuss first; ask before downloading).**
- Use the MaxSAT metadata (52 MB) to pick families, then download only those.
- Measure slack against open weight at the root and after random partial assignments.
- This tests the hypothesis that hard or heavy clauses weaken C(v).
- Done when there is a note with the statistics.

**T20 External baselines (ask before downloading).**
- Build enMaxCDCL and the 2024 exact solvers (MaxCDCL2024, EvalMaxSAT, and possibly others) on macOS.
- Also build a MaxSatz-family solver, ahmaxsat or MaxSatz, if its source is available. On random and crafted instances it beats MaxCDCL by far: in the 2016 evaluation's random unweighted Max-SAT track, ahmaxsat solved 259 instances and MaxCDCL 27.
- Run them on the T17 sets on the same machine.
- Done when there is a comparison table.
- Progress (5 Nov):
  - The baselines are the 2026 versions: UWrMaxSAT, MaxCDCL and WMaxCDCL (each also with SCIP), EvalMaxSAT, enMaxCDCL, and BiqCrunch for Max-Cut. They are built in `external/`, whose README lists the sources and the macOS build settings. No public source exists for ahmaxsat or MaxSatz.
  - The runner runs external solvers (`[external.NAME]` in a grid), and `tools/biqcrunch.py` wraps BiqCrunch.
  - The grids are `tools/grids/t20_baselines.toml` (4,635 runs) and `t20_biqcrunch.toml` (416 runs).
  - The first run was stopped after 1,363 runs. Its progress log and raw outputs are in `results/raw/t20_baselines/`.
  - Caveat (7 Nov): MaxCDCL 2026 prints its `o` lines without flushing and does not catch SIGTERM, so a run killed at the timeout loses the `o` lines still in its output buffer. The best costs of its timed-out T20 runs can therefore be stale, too high; solved runs are unaffected. The other baselines were not checked. The MaxACDC fork now flushes each `o` line (C04).
  - A remark for choosing the next ticket (8 Nov): the T20 grids use 60 s per run, which the user ruled out for the paper on 7 Nov. Rather than finish them at 60 s, the remaining baseline runs could become part of the evaluation's design, with its long timeouts and several seeds.

## Milestone 4: the constraints in the UB

**T21 UB from the pruning constraints (discuss first).**
- Find sets of soft clauses that become inconsistent together with the active pruning constraints, and lower the UB by them. This is sound because the UB only has to cover the assignments the constraints keep.
- Inside its branch, a constraint is hard. So all the sets may share the constraints; only their soft clauses must be disjoint, or their weights split.
- Candidates:
  - per constraint: soft units on its terms beyond its slack must be lost. With weights and repeated terms, the loss is bounded by a fractional knapsack;
  - the same on the running sum after cancellation;
  - simulated unit propagation that respects the constraints: forcing at slack 0, and a conflict past the slack;
  - starting the subset search at the tightest constraints;
  - candidate sets around tight constraints, screened in three steps:
    - quick sampling discards a candidate as soon as it finds an assignment satisfying it. The sampling is consistent, as in min-wise hashing: each clause set keeps a sketch, the first solution under each of k fixed random lexicographic orders (random variable order and polarities). The sketch is computed once and tested against every active constraint. For 2-CNF, greedy assignment with unit propagation finds the first solution in polynomial time;
    - an exact satisfiability check proves the remaining ones inconsistent, using our own small DPLL with constraint propagation first, and an external SAT solver only if the candidates grow;
    - each core found stays valid in the node's whole subtree until one of its clauses is falsified, which pays for the exact checks.
- The constraints in the failed-literal probes, cheaply (raised on 4 Nov). The probes assign literals in the search state. So today every probe assignment updates the constraint counters, and every undo updates them again in reverse, although the UB never reads them. In the T18 profile, this makes a node 10–17% more expensive in cycles on the three dense instances, with C(v) alone. If the probes use the constraints:
  - a probe runs clause unit propagation without touching the constraints. Its literals are already on the trail;
  - if the propagation ends in a clause conflict, the probe has failed, and the constraints are not evaluated;
  - otherwise the constraints that those literals touch are evaluated once, and a negative slack makes the probe fail too. Waiting misses nothing, because within a probe a slack can only fall;
  - the node's constraint values stay untouched. The probe writes its changes into scratch space, which is dropped after the probe, so there is nothing to undo.
- Done when T04 passes, with nodes and time compared with T08 alone.

## Backlog (not ticketed yet; discuss first)

- Choosing the constraints for the sum check: T14 sums every constraint that can still be violated. A subset with more cancellation and less slack may be stronger.
- Cheaper propagation: T13 rescans a constraint after each event, which makes a node 4–5 times as expensive on the paper's dense classes. Per-literal trigger weights kept up to date would avoid the rescans.
- Branching by constraint strength: choose the variable whose C(v) would be strongest.
- Branching inside a constraint: enumerate the allowed patterns when the open terms clearly outnumber the slack.
- Clause learning in the style of MaxCDCL (soft conflicts), with a global orientation so that it stays sound.
- Detecting independent components, a secondary feature.
- Porting the constraints into MaxCDCL.
- Proof logging, using the dominance rule of Bogaerts et al.
