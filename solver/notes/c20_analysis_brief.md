# C20: why MaxACDC's constraints cut so little of the search on harder instances

A brief for an agent that reads the code and the data and proposes hypotheses. Written on 17 November 2026, at commit `e98afdb` on `main`, plus the uncommitted work of ticket C20 named below. Analysis only: run nothing (§6).

Tags: **[V]** verified on 17 November against the code or the data files; **[N]** taken from our notes (`solver/PLAN.md`, `solver/notes/results.md`) and not checked again; **[H]** a hypothesis, not tested.

Names: **MaxCDCL** is the fork without switches, whose search is MaxCDCL 2026's. **MaxACDC** is the fork with its constraints and the current settings (§2.3). In the data files MaxACDC appears as the configuration `rule`, the label `c20_base`, or its switches.

## 0. Summary

- MaxACDC is a fork of MaxCDCL 2026, an exact branch-and-bound solver for unweighted Max-SAT. It adds one pruning constraint per variable (Lemma 2.4′, §2.1), written at the start as hard clauses in exact encodings. A budget limits how many are written (§2.3).
- The user's goal is to show that the constraints matter in practice: instances that MaxCDCL cannot solve fast should become solvable, not easy instances a little faster.
- On 10 instances that MaxCDCL solves within 3 minutes (10 seeds each), MaxACDC takes 0.94 of MaxCDCL's instructions (0.89 to 1.01 at two standard errors). The gains come from three generated classes: 4-regular Max-Cut `reg4` (0.69), two-block Max-Cut `sbm` (0.88) and dense random Max 2-SAT `random_support` (0.84) [N].
- On the 14 larger instances of these three classes that MaxCDCL does not solve in 3 minutes, with an hour each (seed 1), MaxCDCL solves 8 and MaxACDC 7. MaxACDC solves none that MaxCDCL does not. It gains only on the two instances closest in size to the 3-minute ones; on `reg4-190_s3` it does not finish in the hour, while MaxCDCL finishes in 43 minutes [V].
- On the Max-Cut instance `pm1s_100.1` (100 vertices; MaxCDCL 207 s) the constraints give nothing, with or without the budget, and MaxCDCL's search rarely enters an assignment that breaks one of them [N].
- Wanted (§5): explanations and hypotheses for the observations of §4, and reasoned proposals for which instances, which constraints or which way of using them could let the constraints cut the search. No runs.

## 1. The user's framing (17 November)

- "my goal is to show that the constraints idea will be of practical importance"
- "Improving the running time on some benchmark data set from 5 to 4.3 seconds is not exactly useful but opening the door to more instances that can be solved fast will really make the difference."
- "So, our goal should be to look for classes of instances where the constraints can really cut the search."
- On the search: "We still prune the search space by searching exhaustively, when exactly we find the optimum shouldn't be that important." Read a run as one exhaustive branch and bound, in which the best cost found so far prunes.
- There is one type of constraint (Lemma 2.4′). Do not split it into kinds: a constraint with a small bound is the same constraint.

## 2. Background

### 2.1 The constraint

Lemma 2.4′ is in `solver/notes/practical_design_notes.md`, section 1 [N]. For a literal ℓ of a free variable:

    ℓ,  or  Σ_{soft (ℓ ∨ D)} [D = 0] + Σ_{soft (¬ℓ ∨ E)} [E = 1]  ≤  d(¬ℓ) − d₁(ℓ) − 1,  or a hard clause (¬ℓ ∨ R) has R false,

where d(¬ℓ) counts the soft clauses that contain ¬ℓ and d₁(ℓ) the soft unit clauses (ℓ). When an assignment of the other variables breaks the inequality, ℓ true is at least as good as ℓ false. Some optimal assignment satisfies the constraints of all variables at once, and so any subset of them (Lemma 3.1; `solver/maxacdc/FORK.md`, `-acdc-budget`) [N]. The fork takes one literal per variable, the preferred literal: the sign of g_v computed from the soft unit and binary clauses, positive when g_v = 0 (`solver/tools/analysis/c17_inventory.py`, lines 14 to 21) [V].

On unweighted Max-Cut each edge {u, v} gives the soft clauses (u ∨ v) and (¬u ∨ ¬v). Every g_v is 0, so every preferred literal is positive, and for a vertex v of degree d the constraint says: v = 1, or at most ⌊(d − 1)/2⌋ neighbours of v are 0 (a neighbour at 0 counts twice, once in each clause). It forbids v = 0 when moving v to 1 would keep or raise the cut [V on `reg4-190_s3`: every bound is 3, for degree 4].

### 2.2 How MaxACDC writes them

With `-acdc-encode` (`solver/maxacdc/code/core/AcdcEncode.cc`, `encInit`; `FORK.md`), after MaxCDCL's preprocessing, each selected constraint is written once as ordinary hard clauses in its smallest exact form: the plain family (one clause per minimal set of terms above the bound), Sinz's sequential counter, or the generalized totalizer (`encChooseForm`, line 429). The auxiliary variables are not decision variables. No code of ours runs during the search: MaxCDCL's propagation, lookahead, learning and simplification handle the clauses [N].

Example, `reg4-190_s3` [V, `-acdc-encode-dump`]: vertex 1 has the neighbours 99, 101, 109 and 136. Its constraint is the 6 clauses (1 ∨ 99 ∨ 101), (1 ∨ 99 ∨ 109), (1 ∨ 99 ∨ 136), (1 ∨ 101 ∨ 109), (1 ∨ 101 ∨ 136) and (1 ∨ 109 ∨ 136): vertex 1 at 0 never has two neighbours at 0. The constraints of all 190 vertices are 1,140 clauses, 1,132 of them distinct (the graph has 4 triangles); the formula has 760 soft clauses.

### 2.3 The selection (the current settings)

The experiments run MaxACDC with `-acdc-encode -acdc-max-delay=5 -acdc-budget=1 -acdc-order-delay -acdc-order-degree=-1 -acdc-gate-hard-only` (`encSelect`, `core/AcdcEncode.cc`, lines 1022 to 1123) [V]:
- The delay gate (`-acdc-max-delay=5`) acts only when the formula has hard clauses (`-acdc-gate-hard-only`). No instance below has hard clauses, so the gate drops nothing.
- The budget takes the constraints with the smallest estimated encoding first (ties: their degree in short hard clauses, 0 here, then the variable's index) and keeps each one whose estimate still fits in 1 times the clauses of the formula (first fit).

What it keeps [V]:

| instance | formula: clauses | constraints kept | written | all constraints would write |
|---|---:|---:|---:|---:|
| `reg4-160_s3` | 640 | 106 of 160 | 636 clauses | 960 clauses |
| `reg4-190_s3` | 760 | 126 of 190: vertices 1 to 126 (all the same size, so by index) | 756 clauses | 1,140 clauses |
| `random_support-90_s1` | 2,107 (129 unit, 1,978 binary) | 10 of 90 | 1,420 clauses, 252 new variables | 26,049 clauses, 4,633 new variables |
| `sbm-140_s2`; `sbm-180_s1` to `_s3`; `sbm-220_s1` to `_s3` | 2,402; 3,866 to 4,118; 6,010 to 6,144 | 21; 20 to 22; 21 to 22 | | |
| `pm1s_100.1` | 990 | 27 of 100 [N] | | |

The `sbm` graphs are dense (mean degree about 17 at 140 vertices, 22 at 180, 28 at 220), so each constraint is large. The budget was chosen on 16 November on the 3-minute instances: every constraint took 1.11 of MaxCDCL's instructions there, budget 1 0.92 [N].

### 2.4 MaxCDCL's search, the parts that matter here

- An opening: MaxCDCL asks for a solution under caps that double (1, 2, 4, ...) and prints `c LB <cap>` when one fails; the first cap that succeeds gives the first solution [N].
- Then branch and bound with the best cost found as the upper bound UB. The log has a line at each change [V, logs]: `c UB=<cap> fails` for a failed cap of the opening; `c UB=<k> succs, confls=<n>` when a solution of cost below k is found at conflict n (the first such line ends the opening); `c UB=<k> fails, cnfls=<n>` at the end, when the search has shown that nothing costs less than k.
- Most conflicts are soft conflicts, where the lookahead's lower bound (disjoint inconsistent sets of soft clauses) reaches UB: 92% for MaxCDCL on `reg4-190_s3`, 99.9% on `sbm-220_s1` [V].
- MaxCDCL closes its branches with 15 to 20 variables set (median 18), on instances of 60 to 160 variables alike [N; `-acdc-conflict-trail`, §3.3].
- `-init-ub=<cost>` starts the search with that cost as the upper bound [N].

## 3. The data

### 3.1 Ten 3-minute instances, seeds 1 to 10 (`results.md`, "C20: the current rule on 10 seeds") [N]

| instance | MaxACDC / MaxCDCL, instructions | MaxACDC lower on |
|---|---:|---:|
| `gen-maxcut-reg4-160_s1` | 0.69 | 9 of 9 seeds both solve |
| `gen-random_support-80_s3` | 0.84 | 8 of 10 |
| `kbtree9_7_3_5_90_6` | 0.87 (0.42 to 2.77 by seed) | 6 of 10 |
| `gen-maxcut-sbm-140_s1` | 0.88 | 9 of 9 |
| `gen-gnp-d16-90_s2` | 1.00 | 6 of 10 |
| `max_cut_60_420_6` | 1.01 | 4 of 10 |
| `pm1s_100.9` | 1.01 | 5 of 10 |
| `max_cut_60_500_6` | 1.12 | 3 of 10 |
| `threshold128_9` (hard clauses) | 1.13 (the same search on every seed) | 0 of 10 |
| `pm1s_100.1` | neither solves it in 180 s | |
| all | 0.94 (0.89 to 1.01); conflicts 0.93, per conflict 1.02 | |

### 3.2 `pm1s_100.1` (Biq Mac, ±1 weights, 100 vertices, 990 soft clauses, optimum 136) [N]

- Seed 1 to completion: MaxCDCL 207 s and 155,130 conflicts. MaxACDC (27 constraints) 214 s and 150,531. With budget 2: 268 s; budget 4: 257 s; every constraint (100): 284 s, 148,682 conflicts, 1.43 times MaxCDCL's time per conflict.
- With the optimum given at the start (`-init-ub=136`, seeds 1 to 3): MaxCDCL 0.90 of its own conflicts without it; MaxACDC 0.92 of MaxCDCL's conflicts with it.
- MaxCDCL's own search recorded (`-acdc-conflict-trail`, seeds 1 to 3): after the optimum is found, 1.3 to 4.0% of its conflicts lie in an assignment that breaks one of the 100 constraints; before, 8.6 to 13.2%. At its conflicts 16 to 24 of the 100 variables are set (median 18).
- Groups of variables decided first (`c20_core.py`): the best group of 20 variables still keeps 42% of its assignments under the constraints, 50 variables 0.39%. Each constraint needs its variable and more than half of its 7 to 10 neighbours set before it can cut.

### 3.3 Where MaxCDCL's conflicts break a constraint, 8 instances (seed 1; `results.md`, "C20: does the share ...") [N]

The share of MaxCDCL's conflicts after the optimum is found whose partial assignment breaks at least one constraint:

| instance | MaxACDC / MaxCDCL | constraints kept | share, kept constraints | share, all constraints | variables set at a conflict (median) |
|---|---:|---:|---:|---:|---:|
| `gen-maxcut-reg4-160_s1` | 0.69 | 106 of 160 | 10.7% | 13.5% | 20 of 160 |
| `gen-random_support-80_s3` | 0.84 | 9 of 80 | 15.6% | 16.1% | 18 of 80 |
| `gen-maxcut-sbm-140_s1` | 0.88 | 20 of 140 | 0.1% | 0.3% | 15 of 140 |
| `gen-gnp-d16-90_s2` | 1.00 | 11 of 90 | 0.8% | 15.4% | 20 of 90 |
| `pm1s_100.9` | 1.01 | 32 of 100 | 0.4% | 0.8% | 18 of 100 |
| `max_cut_60_420_6` | 1.01 | 9 of 60 | 0.2% | 0.7% | 16 of 60 |
| `pm1s_100.1` | about 1 | 27 of 100 | 0.4% | 1.3% | 18 of 100 |
| `max_cut_60_500_6` | 1.12 | 8 of 60 | 0.1% | 0.3% | 17 of 60 |

### 3.4 The larger instances, an hour of CPU each, seed 1 (`results/c20_frontier.csv`) [V]

| instance | constraints kept | MaxCDCL | MaxACDC | instructions, MaxACDC / MaxCDCL | conflicts, MaxACDC / MaxCDCL |
|---|---:|---|---|---:|---:|
| `reg4-160_s3` | 106 of 160 | 1,316 s | 411 s | 0.32 | 0.37 |
| `reg4-190_s1` | 126 of 190 | not solved, best 56 | not solved, best 56 | | |
| `reg4-190_s2` | 126 of 190 | not solved, best 58 | not solved, best 54 | | |
| `reg4-190_s3` | 126 of 190 | 2,581 s | not solved, best 52 | | |
| `sbm-140_s2` | 21 of 140 | 233 s | 132 s | 0.55 | 0.63 |
| `sbm-180_s1` | 20 of 180 | not solved, best 439 | not solved, best 439 | | |
| `sbm-180_s2` | 22 of 180 | 2,518 s | 2,696 s | 1.03 | 0.998 |
| `sbm-180_s3` | 22 of 180 | 3,351 s | 3,594 s | 1.02 | 0.997 |
| `sbm-220_s1` to `_s3` | 21, 22, 22 of 220 | no solution | no solution | | |
| `random_support-90_s1` | 10 of 90 | 429 s | 587 s | 1.36 | 1.71 |
| `random_support-90_s2` | 12 of 90 | 434 s | 406 s | 0.90 | 0.85 |
| `random_support-90_s3` | 10 of 90 | 1,002 s | 1,037 s | 0.99 | 1.01 |

Names without the prefix `gen-maxcut-` or `gen-`. On `sbm-220` MaxCDCL's opening shows that no cut costs less than 256 and then spends the hour on the cap of 512; MaxACDC also finds no solution. On `sbm-180_s2` and `_s3`, 96 to 98% of each run's time comes after its last better solution (`o_trace`).

### 3.5 `reg4-190_s3` in detail (seed 1) [V]

| | MaxCDCL | MaxACDC |
|---|---:|---:|
| constraints | none | 126 (756 clauses of 3 literals) |
| first solution (cost 62) at conflict | 3,588 | 2,050 |
| cost 54 found at | conflict 11,528, 3.4 s | conflict 38,717, 17.5 s |
| cost 52, the optimum, found at | conflict 226,955, 108 s | conflict 2,276,131, 3,100 s |
| end | proved at conflict 2,232,193, 2,581 s | not proved; 2,513,444 conflicts at 3,597 s |
| conflicts per second | 865 | 699 |
| lookahead calls, share that reach the bound | 2.82 million, 69.7% | 3.58 million, 63.3% |
| lookahead ticks | 2.0e11 | 3.4e11 |
| restarts | 3,190 | 4,165 |
| soft conflicts | 91.9% | 93.0% |

- Every vertex has degree 4, so every cut has an even cost: after 54 the next better cost is 52, the optimum.
- MaxCDCL's optimal cut (its `v` line): 5 vertices at 0 have two neighbours at 0, 2 vertices at 1 have two neighbours at 1, none has three or more. The cut breaks the constraints of those 5 vertices at 0, 4 of them kept (vertices 1 to 126). Its mirror (every vertex moved, the same cost) breaks 2, 1 of them kept. So MaxACDC cannot reach MaxCDCL's optimal cut or its mirror. (18 November, after the report: one move, the violating vertex to 1, turns the mirror into a cut of cost 52 that all 126 kept constraints allow; checked on the `v` line. So an optimum MaxACDC allows lies next to MaxCDCL's.)
- The same generator at 160 vertices (`reg4-160_s3`): MaxACDC 411 s against 1,316 s, the optimum 46 found at 68 s against 493 s. On the 3-minute `reg4-160_s1`: 0.69, lower on every seed (§3.1).
- §3.4 and §3.5 have one seed per instance, and one run says nothing about the noise: on the 3-minute set, `kbtree`'s ratio ranges from 0.42 to 2.77 between seeds.

### 3.6 Runs still going

Started at 23:29 on 17 November, before the user had agreed; the user let them finish. They end by 01:30 on 18 November. On `reg4-190_s3`, an hour each: with `-init-ub=52` MaxCDCL, MaxACDC, and every constraint (`-acdc-encode` alone, 190 constraints); without it MaxCDCL and MaxACDC with seeds 2 and 3. Results: `solver/results/c20_single_reg4-190-s3-ub.csv` and `solver/results/c20_single_reg4-190-s3-seeds.csv`, the outputs in `solver/results/raw/c20_single_reg4-190-s3-*/out/`. Results (added 18 November) [V]:

| seed | MaxCDCL | MaxACDC (126 constraints) |
|---|---|---|
| 1 | 2,581 s; cost 52 found at 108 s | not solved; 52 found at 3,100 s |
| 2 | not solved; 52 found at 32 s | not solved; 52 found at 3,186 s |
| 3 | 2,671 s; 52 found at 23 s | 1,887 s; 52 found at 238 s |
| 1, with `-init-ub=52` | not solved (2.53 million conflicts) | 1,284 s (1.16 million conflicts); every constraint 1,810 s |

### 3.7 What changes as the instances grow (added 18 November, from the files; no run)

| instance | run | constraints kept | terms per constraint: all, kept | literals set before a kept constraint can act (median) | MaxCDCL's run with its best cost at the optimum |
|---|---|---:|---:|---:|---:|
| `reg4-160_s1` | 3 min | 106 of 160 (66%) | 4, 4 | 2 | 90% |
| `reg4-160_s3` | 1 hour | 106 of 160 (66%) | 4, 4 | 2 | 63% |
| `reg4-190_s3` | 1 hour | 126 of 190 (66%) | 4, 4 | 2 | 96% |
| `sbm-140_s1` | 3 min | 20 of 140 (14%) | 18, 12 | 6.5 | 81% |
| `sbm-140_s2` | 1 hour | 21 of 140 (15%) | 17, 11 | 6 | 90% |
| `sbm-180_s2` | 1 hour | 22 of 180 (12%) | 22, 15 | 8 | 96% |
| `sbm-220_s1` | 1 hour | 21 of 220 (10%) | 28, 20 | 10 | not solved |
| `random_support-80_s3` | 3 min | 9 of 80 (11%) | 21, 15 | 6 | 76% |
| `random_support-90_s1` | 1 hour | 10 of 90 (11%) | 23, 17 | 6 | 84% |

- The numbers kept are the runs' own [V]. Which constraints are kept is estimated: the ones with the fewest terms, in place of the budget's order by encoding size [H; on Max-Cut with unit weights the two orders agree up to ties, since the encoding grows with the degree].
- "Literals set before it can act": the bound after dividing by the gcd of the weights, plus 1, as `-acdc-max-delay` counts it (`FORK.md`) [V, computed with `c20_trail.constraints`].
- "Best cost at the optimum": 1 − (time of MaxCDCL's last better solution, from `o_trace`) / its CPU time, seed 1 [V]. The other 3-minute runs: `reg4-160_s2` 84%, `sbm-140_s3` 64%, `random_support-80_s1` and `_s2` 36 and 45%. The other hour runs: `sbm-180_s3` 97%, `random_support-90_s2` and `_s3` 60 and 88%.
- On `sbm` both the share kept and the reach of each constraint fall with the size: the graphs get denser as they grow (edge probabilities fixed), the encodings grow with the degree, and the budget keeps about 21 at every size. On `reg4` and `random_support` neither changes.

## 4. Observations that need an explanation

1. **The gains vanish as the instances grow.** `reg4`: 0.69 at 160 vertices (10 seeds) and 0.32 on `reg4-160_s3`; at 190 one loss and two unsolved by both. `sbm`: 0.88 at 140 and 0.55 on `sbm-140_s2`; at 180 1.02 and 1.03. `random_support`: 0.84 at 80 variables; at 90 0.90 to 1.36.
2. **On `sbm-180` the constraints change the search hardly at all:** MaxACDC's conflicts are 0.998 and 0.997 of MaxCDCL's, while each costs 2 to 4% more instructions. The budget keeps 20 to 22 of 180 constraints.
3. **`reg4-190_s3`:** with 126 constraints of 6 clauses each, MaxACDC runs more conflicts in the hour than MaxCDCL's whole solution and does not finish. Its conflicts are 24% slower and its lookahead reaches the bound less often (63% against 70%). The cut MaxCDCL finds breaks 4 of the kept constraints.
4. **MaxCDCL's search rarely meets the constraints:** on the instances without gains, 0.1 to 0.4% of its conflicts after the optimum lie in an assignment that breaks a kept constraint; on `reg4-160` and `random_support-80`, 10.7 and 15.6%. MaxCDCL closes its branches with about 18 variables set, whatever the size; a constraint can act only when its variable and enough of its neighbours are set.
5. **`sbm` gains on the 3-minute instances** although its kept constraints lie in 0.1% of MaxCDCL's conflicts.
6. **More constraints cost more per conflict and do not cut more:** `pm1s_100.1` with every constraint takes 1.43 times MaxCDCL's time per conflict for 0.96 of its conflicts; on `gnp-d16` all constraints would meet 15.4% of the conflicts after the optimum, the 11 kept 0.8%, and every constraint there took 1.32 of MaxCDCL's instructions [N].

## 5. What we would like back

- Hypotheses that explain §4. For each: (1) the claim; (2) the evidence for and against it, from the code and the data named here; (3) what it predicts that the others do not; (4) the cheapest test, described with its instances and machine time, not run. Rank them by how much of §4 they explain.
- In particular:
  1. Why the constraints meet so little of MaxCDCL's search, and how that should change with the size of the instance.
  2. What happens on `reg4-190_s3`: a property of the constraints, or of how MaxCDCL handles the added clauses (lookahead, learning, restarts, phases, simplification)?
  3. The selection: does the budget (1 times the formula's clauses, ties by the variable's index) hold back gains, and what selection would follow from the lemma rather than from the size of the encoding?
  4. Which instances should let the constraints cut the search (structure, density, spread of degrees, hard clauses, size), and why. Which families of the MaxSAT Evaluation would be candidates.
  5. Anything in the code that looks like a defect or a departure from the lemma.
- The user's own hypotheses (18 November), to confirm or refute with the code and the data: "I find it counter-intuitive that on larger instances we lose the savings. Can it be that we add a smaller percentage of constraints in such cases? Or maybe on larger instances MaxCDCL can dynamically obtain the same information as MaxACDC, or maybe even more aggressive pruning, by finding good upper and lower bounds?" §3.7 has the first numbers for both.
- Plain words, conclusion first. No invented terms; one type of constraint.

## 6. Rules

- Read-only: change, commit or push nothing; write only the report (§8).
- Run nothing: no solver, no build, no experiment. Reading the files and small computations on the CSV files are fine.
- Mark every claim as verified (file and line, or the data) or as a hypothesis.

## 7. Where things are

- Repository: `/Users/konstantin.kutzkov/Desktop/Code/MaxACDC`, branch `main`.
- The fork: `solver/maxacdc/code`. The constraints: `core/AcdcEncode.cc` (`encInit`; `encSelect` from line 1022; `encChooseForm` at line 429). MaxCDCL's search and lookahead: `core/Solver.cc`, `core/FurtherLA.cc`. Options: `simp/Main.cc`. The original MaxCDCL 2026: `solver/external/maxcdcl-2026/src/MaxCDCL2026/code`.
- Documentation: `solver/maxacdc/FORK.md` (switches), `solver/PLAN.md` (ticket C20), `solver/notes/results.md` (the sections "C20: ..." of 16 and 17 November), `solver/notes/practical_design_notes.md` (Lemmas 2.4′ and 3.1), the earlier analysis `solver/notes/c13_review_brief.md` and `c13_review_report.md`.
- Data:
  - The hour runs: `solver/results/c20_frontier.csv` (one row per run: `status`, `user` = CPU seconds, `conflicts`, `instructions`, `best`, `lb`, `o_trace` = "seconds:cost" of each better solution); complete outputs in `solver/results/raw/c20_frontier/out/maxcdcl/` and `.../rule/` (MaxACDC), with the `c UB=` lines and the statistics at the end.
  - The 10 seeds: `solver/results/c19_progress_c20_base.csv` (MaxACDC), `c19_progress_maxcdcl.csv`, `maxcdcl_baseline.csv` (MaxCDCL).
  - `pm1s_100.1`: `solver/results/c20_single_pm1s1.csv`, `c20_trail_pm1s1.csv`, `c20_core_pm1s1.csv`; the conflict trails in `solver/results/raw/c20_trail/` (large); `-init-ub` outputs in `solver/results/raw/c20_initub/`.
- Instances: `data/generated/c19/` and `data/converted/data/generated/c19/` (Max-Cut edge lists converted to WCNF), made by `solver/tools/gen.py`: `reg4` random 4-regular graphs, unit weights; `sbm` two blocks, edge probability 0.05 inside and 0.2 across, unit weights; `random_support` the paper's dense random Max 2-SAT (`scripts/verify_dense_max2sat_random_models.py`). `pm1s_100.1`: `data/converted/data/biqmac/all/mac/rudy/pm1s_100.1.wcnf`.
- Tools: `solver/tools/analysis/c20_frontier.py`, `c20_single.py`, `c20_trail.py`, `c20_core.py`, `c19_progress.py`.

## 8. The report

Write `/Users/konstantin.kutzkov/Desktop/Code/MaxACDC/solver/notes/c20_analysis_report.md`; if your session cannot write there, write `c20_analysis_report.md` in your own working directory and give its path in the thread. It has:

- a summary of at most ten lines;
- the hypotheses, ranked, in the form of §5;
- answers to the five points of §5;
- what you could not follow or did not cover.

When the report is written, say so in the thread.
