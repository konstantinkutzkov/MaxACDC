# C39 design, part 2: run with the constraints, drop them when they do not work (25 November)

## The goal

MaxACDC starts with its constraints in the clauses, as with the default switches today. During the search it judges them by what they do in its own search, and drops the ones that do not pay. When none pays, it goes on as MaxCDCL in the same run. The goal stays: "Never be much worse than MaxCDCL, win whenever you can."

What the user asked for:
- 25 Nov: "Oh, we are trying to predict if the constraints would work without even using the constraints??? This is nonsense, we must use the constraints' performance and then drop them if they don't work".
- 25 Nov: "But don't we already have an approach only for MaxACDC that we can extend to WMaxACDC?", then "Yes, design the drop rule in MaxACDC first": the rule builds on MaxACDC's per-constraint counters (`-acdc-use`) and goes to WMaxACDC after it works (C41).
- Still valid from the first design (`notes/c39_design.md`, 20 Nov): decide from the solver's behaviour, no prediction from structural features; no restart from scratch; "a small increase in running time is better than a big memory usage"; "There is no need to overengineer things here."

This replaces the dormant trial (sections 1 to 4 of `notes/c39_design.md`) as the decision. The trial's code stays until this rule works, then goes.

## What the design rests on

- **The counters** (`-acdc-use`, C15 and C20; `core/AcdcUse.cc`). Every clause the encoder writes gets a number and counts its uses by kind: in a conflict analysis of the search (`ms`), forcing a literal in the lookahead or the search (`lk_forced`, `ms_forced`), in the trace-back of a lookahead contradiction (`lk_core1`, `lk_core2`), in a lookahead call that ended in a cut (`lk_cut`), forcing an auxiliary literal (`lk_aux`, `ms_aux`). The number follows the clause through MaxCDCL's root steps, the relocations and the opening's rebuilds. The counters only read: the search is the same with and without them.
- **Our flag.** Each clause of ours carries the `acdc` bit (C18, step 7), also in the copy that MaxCDCL saves for the opening's rebuilds (`savedClauseAcdc`).
- **Removal.** MaxCDCL's `removeClause` detaches a clause, clears a reason that points to it and frees it. MaxCDCL removes satisfied original clauses at level 0 (`simplify`), so removing ours at the same point leaves no structure pointing to them.
- **Safety.** Leaving out any subset of the constraints is safe: the optimal assignment of Lemma 3.1 satisfies every subset (the comment at `-acdc-budget`, C20 step 3).
- **C20's lesson** (16 Nov, `notes/results.md`): firing is not helping. A forced literal may be one that MaxCDCL would have found anyway. On C20's 10 instances nearly every constraint forced literals and took part in lookahead contradictions, on the losses as much as on the gains. So "no use" finds dead weight; whether a busy constraint pays needs more.
- **The seed check** (25 Nov): rates measured over many events hold across seeds; times and outcomes do not.

## 26 November: features first, the model later

The user: "Please present again what we are testing exactly? Let us rather collect features from such runs on which we can later fit a model. It seems like we are now designing a model and then collecting labels, right?", then "Yes, add the features to the observe mode. And we will slowly collect data also from other instances". So the rule below (two shares and a threshold of 2, chosen before any data) is no longer what gets tested. The observe mode records features at each check of MaxACDC's own run (`maxacdc/FORK.md`, `-acdc-drop-observe`: the shares, the search's and the lookahead's counts, the work by kind, the conflicts by kind, levels, LBD and backjumps, the bounds, the memory). Each instance gets the outcome against MaxCDCL, with MaxCDCL's seed spread as the noise reference. A decision model is fitted on these once there is enough data, cross-validated by family and compared with always keeping and always dropping the constraints. The data are collected slowly, also from other instances. Units and the encoder's implied literals stay out of any decision: they cannot be dropped.

## The design

### 1. The unit: one constraint

A constraint is dropped with all the clauses it owns: its guard, its counter's clauses, its own escape definitions. Escape chains that several constraints share (owner −1 in the counters) stay until every constraint is dropped. The auxiliary variables stay without clauses; MaxCDCL decides them in the last phase as today, and any value is right for them.

What cannot be dropped (26 Nov, from the checks' encoder summaries): the constraints written as units (a negative bound without escapes) and the literals that the encoder's escape tests find implied (`esc_units`) are fixed at the root before the search, so the same run cannot take them back. They cost nothing during the search. `circuit-debugging` has 23,915 such units, the 23,930 variables fixed before its search, and they may be where its gain comes from; `maximum-common-subgraph` gets 325,960 implied literals and only 2 clauses.

### 2. What is measured, per window between two checks

- **Use of a constraint:** the progress events in which one of its clauses takes part: conflict analyses of the search (`ms`) and lookahead calls that end in a cut (`lk_cut`). Each event counts once per constraint (a stamp per constraint), however many of its clauses take part. Forcing a literal is activity and does not count.
- **Cost of a constraint:** the visits to its clauses in propagation (the search, the lookahead, the simplification of learnt clauses), counted where a propagation loop reads a clause after the blocker test, only for clauses with our flag. A clause that never propagates still costs its visits (`generalized-hypertree-width`: 329,214 clauses of ours), so assignments alone would miss it.
- **Shares of the whole run:** the cost share, our clauses' visits over all clause visits; the use share (the conflict share in the records), the conflicts with any clause of ours over all conflicts, those found by the lookahead's bound included.
- **Propagation** (added 26 Nov; the user: "But this accounts only for conflicts and not for unit propagations", then "Yes, add the propagation share"). A conflict counts a clause only when the analysis resolves it, so a literal forced at an earlier level, or forcing that steers the search to a better solution, counted for nothing. Now also counted: the original literals forced by propagation in the search and in the lookahead, all of them and those our clauses force, and per constraint. Auxiliary literals are cost, not use. The propagation share is ours over all; below half the cost share means that our clauses force literals at less than half the average rate per clause read.

### 3. When the checks run

- At level 0, at the point where MaxCDCL removes satisfied original clauses.
- On a clock of work, so that a run repeats exactly (C42), not on CPU time, which the machine's load changes. Built (26 Nov): MaxCDCL's own propagation ticks (`ticks + lk_ticks + s_ticks`). The first build counted clause reads, which ran at 0.1 to 17 million per CPU second on the checks' eight instances; the ticks run at 17 to 249 million.
- The first check after V0 ticks: 5×10^9, about a minute at the median of 80 million ticks per CPU second (the old trial's minute); then at doubling intervals: V0, 2 V0, 4 V0, and so on.
- The clock's limit: where MaxCDCL's time goes outside propagation (`circuit-debugging`, `overcommitted-scheduling`, `iam-privilege-escalation-repair`: 17 to 23 million ticks per second), the first check comes after three to five minutes. The alternative is CPU time: even, but the moment of a drop would then depend on the machine's load.

### 4. The rule at each check

1. **All or none first.** If both the conflict share and the propagation share over the last window are below the cost share divided by r (r = 2 proposed), drop every constraint and the shared chains: their part in the proofs and in the propagation is far below their part of the work. The run goes on as MaxCDCL with the clauses learnt so far (they stay valid).
2. **Otherwise, one by one.** Drop each constraint that neither took part in a conflict nor forced an original literal in the last window.
3. The records also give each test alone (`all_conflicts`, `all_props`) and the constraints without a conflict (`unused_conflicts`), so that experiment 1 shows which measure, if either, separates the outcomes.
4. **Never add back** in this version.

In the opening, MaxCDCL rebuilds its clauses from the saved copy after each failed cap: the rebuild skips the clauses of dropped constraints (a mark per saved clause), and the counters' saved positions follow the skip.

### 5. Records

One line per check: `c acdc-drop {"check": i, "visits": ..., "cost_share": ..., "use_share": ..., "dropped": ..., "alive": ..., "all": 0 or 1}`, and in the counters' file the check at which each constraint was dropped. With these, every run records how the decision came about.

### Switches (working names)

- `-acdc-drop`: the rule on. It needs `-acdc-encode` and turns the counters on; their file stays optional.
- `-acdc-drop-observe`: computes and records every decision but drops nothing, so the search stays MaxACDC's.
- `-acdc-drop-first=<visits>` (V0) and `-acdc-drop-ratio=<r>`.
- For the checks only: `-acdc-drop-force=all` (drop every constraint at the first check) and `-acdc-drop-force=random:<seed>` (drop a random half of the living ones at each check).

## Checks

1. Without `-acdc-drop`: the search the same as the current build in all configurations on the gate's instances; the new counters' cost in instructions, with and without them.
2. `-acdc-drop-observe`: the search the same as MaxACDC's.
3. Safety: the forced drops on the gate's instances and the small files of the 560: every answer the known optimum, every model checked, no dropped clause back after a rebuild.
4. Memory: the dropped clauses' memory is freed; the peak not above MaxACDC's.
5. The gate (debug build, sanitizers).

## Experiments (each on the user's go)

1. **Observe mode on instances with known outcomes, before any dropping code.**
   - The instances, and why:
     - the 7 of the seed check, with labels over three seeds: `circuit-debugging` a gain, `tpr` a loss, 5 without an effect on average;
     - `decision-trees` and `overcommitted-scheduling`: one path only, since the seed cannot reach their search; gain 0.57 and loss 1.12 on that path;
     - `generalized-hypertree-width`: the fault (MaxACDC 58 conflicts per second against MaxCDCL's 7,639);
     - the 21 Max-Cut instances of the first sample: one seed; gains on 9 of the 11 spin glasses (0.32 to 0.65; losses on the two shortest runs), mostly even and losses on the 10 `pm1s` graphs.
   - The run: MaxACDC only (observe mode leaves its search unchanged), at most 300 s each, 31 runs. About an hour of CPU, about 12 minutes six at a time.
   - The question: would the rule drop the constraints where they lose (`tpr`, hypertree width, the `pm1s` losses) and keep them where they win (the spin glasses, `circuit-debugging`)?
   - If yes, the drop runs follow (experiment 2).
   - If the use share stays high on the losses too (C20's lesson), the counts cannot judge busy constraints. The next step is then a reference: a copy without the constraints, or a necessity check (repeat a sample of the cuts without our clauses; a cut that fails without them needed them).
2. **The drop runs:** MaxACDC with `-acdc-drop` against MaxCDCL, three seeds, on the same instances. Never much worse on the losses, the gains kept.
3. **The port to WMaxACDC** (C41, steps 4 and 5): the counters, the mark in the saved copy, the rule.

## Order of the work

1. The visit counters and the once-per-event use (check 1). Done 26 Nov.
2. Observe mode and the records (check 2). Done 26 Nov (`maxacdc/FORK.md`; checks passed, `notes/results.md`); then experiment 1 on the user's go.
3. Dropping: removal at level 0, the rebuild's skip, the records in the counters' file (checks 3 to 5).
4. Experiment 2 on the user's go.

## Risks

- **Busy is not useful** (C20). The use share may be high wherever the constraints are busy, losses included. Experiment 1 tests this before any dropping code exists.
- **Counter encodings.** Their auxiliary clauses take part in many analyses as reasons for auxiliary literals, which might inflate the use share. Not so: a counter's clauses can end in a conflict only through its guard clauses, the only ones that restrict, so every conflict with a constraint's clause also has one of its guards. The variant that counts guards only gives the same shares on 7 of the checks' 8 instances; on `overcommitted-scheduling` it is lower (47% of the conflicts against 52%), where escape definitions that several constraints share take part without a guard. It stays in the records.
- **Effects before the first check cannot be undone:** the encoder's time and memory, and MaxCDCL's start-up with our clauses (`threshold128_9`: its constraints were all removed without a single use and the run still needed 1.46 times the conflicts).
- **After a drop the path still differs from MaxCDCL's,** like another seed: no harm on average, but single runs vary.
- **Constraints that act late.** On Max-Cut the trial's probes separated best under the last upper bound. An early drop of all could lose them; the first check at about a minute and the doubling windows limit this, and adding back is left out.
- **The visit counter sits in the hottest loop.** Check 1 measures its cost; if it is too high, count assignments instead (C20's cost), which misses clauses that are visited but never propagate.

## Not in this design

- Adding dropped constraints back.
- A copy without the constraints, and the necessity check: only if experiment 1 shows that the counts cannot judge.
- WMaxACDC: after MaxACDC's version is evaluated.
