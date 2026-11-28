# C39 design: a trial run that decides whether to add the constraints (20 November)

**25 November: no longer the decision.** The user: "Oh, we are trying to predict if the constraints would work without even using the constraints??? This is nonsense, we must use the constraints' performance and then drop them if they don't work". The design that replaces sections 1 to 4: `notes/c39_drop_design.md`.

## The goal

MaxACDC starts as MaxCDCL. During a trial of about a minute it measures how much its constraints would cut. Then it adds them to the same run, or goes on without them. This bounds the harm where the constraints do not help (C37) and keeps the gains where they do (C35).

What the user asked for:
- "evaluating the solver behavior for a short time and then deciding the best course of action"; no prediction from structural features.
- "Would this work such that we don't have to start MaxACDC from scratch?"
- "Why not compute them before the run and decide if we should use them? This could also help analyzing which constraints to use."
- "Recording conflicts explicitly might be space consuming, why not check conflicts earlier." And: "a small increase in running time is better than a big memory usage."
- "evaluate some of them during the trial run and see if they would have triggered unit propagation cascades, this could not be caught by conflicts alone."
- "What about lookaheads then? Would they be evaluated on sample or similar?"
- "the sample does not need to be really small. We can afford some small overhead for a few minutes."
- "There is no need to overengineer things here."

## What the design rests on (`notes/results.md`, 20 November)

- **Computing the constraints is cheap.** The encoder takes 2 ms on `bipartite 0.7-1`.
- **MaxCDCL's main search is light; the lookahead is where the time goes.** Per conflict, the main search makes 1.1 to 1.7 decisions and propagates 40 to 70 literals. The lookahead does 73 to 419 times as many propagations. In a minute MaxCDCL calls the lookahead 54,000 to 170,000 times, and 62 to 71% of the calls close their node.
- **The share from recorded conflicts predicts the gain only roughly.** One or two minutes of MaxCDCL give a chance of 0.87 to 0.90 that a gain shares more than a loss, mostly by class. The share runs too high while the upper bound is above the optimum.
- **The totals hide what happens node by node.** In C35's screen, MaxACDC's lookahead closes its node no more often per call than MaxCDCL's where the constraints gain (2 to 10 points less often on the spin glasses). Those totals are over different nodes, so only a comparison on the same node can say what the constraints add to the lookahead.
- **A restart from scratch is costly.** C26's two phases took 1.33 times as long as MaxACDC with the same budget from the start.
- **Adding the constraints mid-run is sound.** Lemma 3.1's optimal assignment satisfies every constraint at any time, and MaxCDCL's learnt clauses stay valid.

## The design

### 1. Dormant constraints

- At the start, `encInit` computes the constraints and writes the kept ones as now: clauses plus auxiliary variables. The clauses go into a list and watch lists of their own, so they take no part in MaxCDCL's search or lookahead.
- The auxiliary variables are not decision variables, as now. They must be kept from MaxCDCL's elimination, since they occur in no attached clause.
- Garbage collection (`relocAll`) also moves the dormant clauses.
- MaxCDCL may eliminate or merge original variables during the trial.
  - When the clauses are attached, a constraint that uses such a variable is left out. Any subset of the constraints is safe.
  - In the probes such clauses are slightly inexact, which a measurement can bear.

### 2. The conflict check: every conflict, in the main search

- At each conflict of the trial, the check scans the kept constraints against the current assignment.
  - A constraint is violated when its variable has the excluded value, all its escapes are false, and the weight of its true terms is above its bound.
  - The check reads; it changes nothing.
- It records:
  - the conflicts with a violated constraint (the share of C35's trials, without files);
  - for each violated constraint, the decision level at which it became violated, against the conflict's level. This gives the levels the constraint would have saved.
  - the counts per constraint.
- Cost: 300 to 4,000 reads per conflict on our instances, against MaxCDCL's 0.8 to 23 million instructions. That is about 0.1 to 0.2%.

### 3. Lookahead probes: a sample of the open nodes

- **Where.** After a lookahead call that does not close its node, so that MaxCDCL will branch there. The probe runs with probability p, by default 1/4.
- **What, on a probe level:**
  1. Bring the dormant clauses up to date with the node's assignment, in one pass over them.
     - A false clause: the node is closed by a violated constraint.
     - A unit clause: its literal is queued.
     - Otherwise the clause gets new watches.
  2. Run unit propagation over the normal and the dormant clauses. A conflict means the node is closed by propagation. This includes cascades through several constraints.
  3. Otherwise, compute the lookahead's bound with the dormant clauses active. If the bound reaches the upper bound, the node is closed by the bound.
  4. Undo the probe level.
- **No trace.** The bound is computed in a probe mode that skips everything the lookahead does besides computing the bound:
  - the random draw of its gate (`Qs`, `drand`);
  - its fixing of literals (`fixByLookahead`, the units it enqueues);
  - its hardening (`hardenFromQuasiSoftConflict`);
  - its conflict clause (`LHconfl`);
  - its statistics (`LOOKAHEAD`, `nbLKsuccess`, `totalPrunedLB`, the `Qs` counts, its static variables);
  - its ticks (`lk_ticks`), which decide MaxCDCL's phase switches.
- **It records:**
  - the probes, and how each ended: closed by a violated constraint, by propagation, by the bound, or still open;
  - per constraint, the clauses that took part in the closing conflict or core, from the owner records of `-acdc-use`.
- **Cost.** Probing one failing call in four adds about 10% during the trial and gives 5,000 to 13,000 probes per minute. Probing every failing call adds about 40%.

### 4. The decision, and attaching the clauses

- **When.** At the end of the trial: by default 60 s of CPU, set by a switch.
- **The measures.** The probes' closing rate (closed in any of the three ways), and the conflict share.
- **The rule.** Attach when the closing rate passes a threshold. The threshold, and whether the conflict share adds anything, come from the calibration (experiment 1).
- **Attaching.**
  - It happens at the first restart after the trial at which MaxCDCL holds a solution. After its first solution MaxCDCL never restores its start state.
  - The dormant clauses move into the normal watch lists at level 0. A false clause proves the upper bound optimal and ends the search; a unit clause propagates.
- **No solution by the end of the trial** (`t6pm3-8888` has none in 300 s). The clauses are attached at the first solution. Attaching during the opening would mean entering its saved start state; that is left for later.
- **Not attached.** The dormant clauses are freed.

### Switches (working names)

- `-acdc-trial=<seconds>`: default 0, off, which is MaxACDC as today. It needs `-acdc-encode` and the default's settings.
- `-acdc-trial-sample=<p>`: default 0.25.
- `-acdc-trial-observe`: never attach. For the calibration and for check 2.
- The decision's threshold, once it is calibrated.
- The output line `c acdc-trial {...}` gives:
  - the trial's time and conflicts, the conflict share and the levels saved;
  - the lookahead calls, the failing calls, the probes and how they ended;
  - the decision, when the clauses were attached, and the constraints attached and left out.

## Checks

1. Without `-acdc-trial` the search is unchanged, as for every switch.
2. With `-acdc-trial-observe` the search is MaxCDCL's, conflict for conflict: the same conflicts, decisions and propagations, on instances of several families. This shows the probes leave no trace and catches what an audit of the lookahead misses.
3. With attaching, the gate: the fuzz configurations and the regressions, with and without hard clauses.
4. The trial's cost in instructions on the panel: within about 10% at p = 1/4.

## Experiments (each on the user's go)

1. **Calibration.** Observe mode on the 50 instances of C35's trials, at 60 s and 120 s. The probes' closing rate and the conflict share are set against the outcomes fixed before those trials (`tools/analysis/c35_trial.py`).
2. **End to end.** The whole policy (trial, decision, attaching) against MaxCDCL and MaxACDC, on C24's five (seeds 1 to 4) and C35's screen, by C24's rule.

## Order of the work

1. The dormant constraints, then check 2 with nothing else switched on.
2. The conflict check.
3. The probes, then check 2 again.
4. Attaching, then the gate.
5. The calibration runs, then the rule, then the end-to-end runs.

## Risks

- **The lookahead's side effects.** The probe mode needs an audit of `lookahead_()` and the code it calls. Check 2 catches what the audit misses.
- **A loose upper bound.** The share ran too high while the upper bound was above the optimum, and the probes may too. The calibration will show it.
- **Elimination.** MaxCDCL eliminates variables during the trial, and a constraint that uses one is lost.
- **The hardest instances.** On them the decision may come before MaxCDCL's first solution.

## Not in this design

- Choosing which constraints to keep from the trial's counts. C25 found that a choice made from recorded conflicts did not carry over to another seed. The counts are recorded for a later step.
- Removing the constraints later in the run.
