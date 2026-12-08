# The paper: its outline, its theorem and its evidence (C35 to C38)

Written on 19 November 2026, after C33. The user set the four parts of the paper: "Some large known instances where
we show clear gains like the above ones. Some classes of instances where we show that constraints matter, ideally with
some proofs. Here we can also create some synthetic data in order to analyze the behavior. It is completely fine to
have classes of instances where the constraints don't help. But there they should not do much harm. Ideally, as a
bonus applications outside of the benchmark datasets where constraints do help." On the outline below, the user said:
"Yes, sounds great actually, especially the clean theoretical result". Then, on one ticket for all of it: "I would rather
for 4 tickets. We have time, there is no deadline for a journal submission and we can work slowly now that we have
some publishable experimental results". One ticket per part: C35 (part 1), C36 (part 2, with the theorem of section
1), C37 (part 3), C38 (part 4).

MaxACDC means its default since the evening of 19 Nov: both kinds of constraint at a budget of 2 each (PLAN.md, C33).
MaxCDCL runs only in its default version, as the benchmark.

## MaxSAT without hard clauses

When every clause of the original unweighted formula is soft, we choose default MaxACDC and enable its budgeted pruning constraints during preprocessing. This is the setting in which the constraints were originally derived for Max 2-SAT. Every complete assignment is feasible, so flipping one variable requires only a comparison of the two objective values. The same argument applies to clauses of any length. [Derivation of the pruning rule](practical_design_notes.md)

Fix a variable $v$, a preferred value $p_v$, and an assignment $y$ to its neighbours. Let $s_b(y)$ count the clauses containing either polarity of $v$ that are satisfied when $v=b$. Only those clauses can change under the flip. The original constraint allows the nonpreferred value $1-p_v$ only when $s_{1-p_v}(y)>s_{p_v}(y)$. Its companion allows the preferred value only when $s_{p_v}(y)\ge s_{1-p_v}(y)$. Together they retain the better value, with ties going to $p_v$. The preferences can have either polarity.

To see why several such constraints can be added together, take an optimal assignment that maximizes the number of variables at their preferred values. A strictly improving flip would contradict its optimality. A tied flip from a nonpreferred to a preferred value would contradict the second choice. This single assignment therefore satisfies every comparison, including any subset selected by the encoder's budget.

| All-soft input | Plain MaxCDCL | Default MaxACDC | Run limit |
|---|---:|---:|---:|
| circuit-debugging `a2bc02ec50` | 75.24 s | 59.21 s | 1 hour |
| SeanSafarpour `80c990ab54` | 2,284.91 s | 602.07 s | 1 hour |
| circuit-debugging `6bdbc55571` | 0.63 s | 0.93 s | 20 s |
| SeanSafarpour `d92e0a0b5d` | 6.10 s | timeout | 20 s |

The times include preprocessing and search at the default seed. Each solver was faster on two of the four inputs in these tests. The all-soft default follows the structure of the dominance rule. Its runtime benefit remains an empirical question, including within a single application family. [One-hour pilot](../results/raw/abc_hour_pilot_01/runs.csv) · [Additional instances](../results/raw/selector_v1_sibling20/runs.csv)

The separate six-case challenge fixes two cases each from Max-Cut, set covering and Ramsey numbers. On the completed Max-Cut case `116eca7dc4`, plain MaxCDCL proved cost 75 in 44.68 s and default MaxACDC proved and verified the same cost in 20.37 s. Both runs allowed one hour. The table for the full roster records every case, including its status and the original witness check. [Six-case challenge](../results/selector_v1_allsoft_hour.csv)

## 1. The theorem: every variable becomes a function of its neighbours (C36)

**Setting.**
- **The formula.** An unweighted Max-SAT formula F with hard clauses H and soft clauses S over n variables. In its
  interaction graph G_F, two variables are adjacent when some clause, hard or soft, contains both.
- **Assignments.** An assignment x is feasible when it satisfies H. sat(x) is the number of soft clauses it
  satisfies, and flip_v(x) is x with v changed.
- **The constraints.** Every variable v has a preferred literal ℓ_v, chosen by any rule, and two constraints:
  - **C(ℓ_v), Lemma 2.4′, strict.** It excludes x if ℓ_v is false in x, flip_v(x) satisfies the hard clauses that
    contain v, and sat(flip_v(x)) ≥ sat(x).
  - **C′(v), the new one, non-strict** (`notes/c33_design.md`). It excludes x if ℓ_v is true in x, flip_v(x)
    satisfies the hard clauses that contain v, and sat(flip_v(x)) > sat(x).
- **F⁺** is F with both constraints for every variable.

Only the clauses that contain v change under the flip, so both constraints of v depend only on v and its neighbours
in G_F.

**Theorem.**
- **(a)** OPT(F⁺) = OPT(F).
- **(b)** For every variable v and every assignment y of its neighbours, at most one value of v satisfies, together
  with y, the hard clauses that contain v and both constraints of v.
- **(c)** Let I be an independent set of G_F. Two models of F⁺ that agree outside I are equal. Hence F⁺ has at most
  2^(n − α(G_F)) models, where α is the size of a largest independent set.
- **(d)** If every variable outside I is assigned, unit propagation over the clauses written assigns every variable of
  I, or reaches a conflict. So a search that branches on the variables outside I first has at most 2^(n − α(G_F))
  leaves.

**Proof.**
- **(a)** Among the optimal feasible assignments of F, take x* with the most variables at their preferred values
  (Lemma 3.1's choice).
  - No C′(v) excludes x*: otherwise flip_v(x*) would be feasible and better than the optimum.
  - No C(ℓ_v) excludes x*: v would be at its non-preferred value in x*, and flip_v(x*) would be feasible, optimal and
    have one more variable at its preferred value.
  - So x* is a model of F⁺. The constraints only remove assignments, so OPT(F⁺) = OPT(F).
- **(b)** Let x₀ and x₁ extend y with ℓ_v false and with ℓ_v true.
  - If one of them falsifies a hard clause that contains v, at most the other is left.
  - Otherwise each is the other's flip, and the flip satisfies the hard clauses that contain v. Then C(ℓ_v) excludes
    x₀ exactly when sat(x₁) ≥ sat(x₀), and C′(v) excludes x₁ exactly when sat(x₀) > sat(x₁). Exactly one of the two
    holds, so exactly one of x₀ and x₁ is left.
- **(c)** Let x and x′ be models of F⁺ that agree outside I. Every neighbour of a variable v ∈ I lies outside I,
  because I is independent. So x and x′ agree on v's neighbours, and by (b) also on v.
- **(d)** Take a variable v ∈ I whose neighbours are all assigned.
  - If a hard clause that contains v excludes one value, that clause is unit and sets the other value.
  - Otherwise every hard clause of an escape has a true literal in its rest. Unit propagation then makes every escape
    literal of v false (each escape literal implies that its rest is false). The encoding of the constraint that
    excludes v's other value then sets v: its terms are all assigned, and they exceed its bound.

  This holds for the plain form, whose clauses then become unit. The step through the counters (Sinz's sequential
  counter and the totalizer: their auxiliary literals follow their inputs upward and reach the guard clause) **is
  still to be written out in full for each form**.

Lemma 2.4′'s constraint alone gives none of (b) to (d). It restricts only the non-preferred value, so a variable
whose non-preferred value is strictly better keeps both values.

**Corollaries** (unweighted Max-Cut, every vertex preferring 1).
- **The rule.** A vertex is at 1 exactly when at most half of its neighbours are at 1. On a 4-regular graph: at most
  two neighbours at 1.
- **Degree 1.** A vertex is equivalent to the negation of its neighbour, which is the classic reduction.
- **Degree 2.** A vertex with neighbours a and b is ¬(a ∧ b).
- **Odd degree.** There are no ties, so every vertex takes its strict best response, and the preferred value plays no
  role.
- **The bound on simple families.** For a d-regular graph, α ≥ n/(d + 1), so at most 2^(n·d/(d+1)) models. For a
  bipartite graph, at most 2^(n/2).

**Brute-force check** (`tools/analysis/c36_models.py`, seed 1): random d-regular graphs, every assignment.

| d | n | α | all assignments | Lemma 2.4′ only | both kinds | bound 2^(n−α) |
|---|---:|---:|---:|---:|---:|---:|
| 3 | 18 | 8 | 262,144 | 20,614 | 88 | 1,024 |
| 4 | 18 | 6 | 262,144 | 10,204 | 107 | 4,096 |
| 5 | 18 | 6 | 262,144 | 29,016 | 30 | 4,096 |
| 6 | 18 | 5 | 262,144 | 16,134 | 49 | 8,192 |

All 16 graphs (n = 12, 14, 16, 18) are within the bound, and the maximum cut over the assignments with both kinds is
the maximum cut. The counts with both kinds are far below the bound, because the vertices outside I must also be at
their best value. The bound is a worst case.

**Why degree matters** (observations to develop into statements).
- **When a constraint acts.** On a d-regular graph:
  - Lemma 2.4′'s constraint acts once a vertex and ⌊(d − 1)/2⌋ of its neighbours are at 0;
  - the new one acts once a vertex and ⌊d/2⌋ of its neighbours are at 1.

  Both act after about d/2 assignments around the vertex.
- **What a constraint costs.** Their plain encodings have C(d, ⌊(d−1)/2⌋ + 1) and C(d, ⌊d/2⌋ + 1) clauses: 6 and 4
  at d = 4. That grows like 2^d / √d.
- **So** the constraints are strong and cheap on sparse graphs and weak and costly on dense ones. Every constraint
  costs 1.5 times the formula on the `reg4` graphs and 23 times on `gnp-d16` (C34).

## 2. The four parts and their evidence

1. **Large known instances with clear gains (C35).** Candidates on disk:
   - the MaxSAT Evaluation's spin glasses (`maxcut/spinGlass/toolBarTeam`, `t3pm3-5555` to `t7pm3-9999`): ±1 Ising
     instances on 3D tori, 6-regular, with ties at 3–3. `t7pm3-9999` is the one under the ultimate objective;
   - `spinGlass/HanLin`;
   - the Biq Mac library (`data/biqmac`: the rudy Max-Cut sets such as `pm1s`, `pm1d` and `g05`, and its Ising set);
   - the rest of the evaluation's `maxcut` family.

   First a scan, MaxCDCL against MaxACDC, to find where the gains show. New optima of known instances need an
   independent check, by MaxCDCL's default with a much longer limit or by another exact solver.

   **Only known public instances count as evidence here and in part 3** (20 Nov; the user: "Synthetic graphs should
   only be used for the analysis of the approach, when constraints help and when they don't. We first have to make
   sure there are enough many graphs where our approach yields benefits. We should not write a paper by inventing
   datasets on which our approach would work."). Our generated graphs (`reg4`, `sbm`, `random_support`, `gnp`; all
   five of C24's design instances, `reg4-190_s2` with its optimum 54 included) belong to part 2. MaxACDC's default was
   chosen on those five, so its settings were tuned on generated graphs; parts 1 and 3 are where they are judged.

   **Extended and adapted benchmarks** (20 Nov; the user: "Instances that are more than 10 years old are clearly not
   relevant. Yet, the applications behind these instances should be still relevant. And for well-established families
   of random instances, we can generate larger ... It seems that many of the benchmarks are not really relevant today
   and we need to extend or adapt them. Here, some kind of semi-synthetic data generation approach can be used").
   Proposed rules, so that such instances are not datasets made for MaxACDC:
   - The model comes from the application behind a known family, or it is an established random model, and it is
     cited. Its parameters come from the application or the literature, not from where MaxACDC gains.
   - The sizes are swept up to where MaxCDCL stops, and every generated instance is reported.
   - Each sweep includes controls where the theory predicts no gain (odd degree, dense graphs).
   - Models, parameters, seeds and the comparison are fixed before the runs. The generators and instances are published.

   Candidate families (ticket C40), proposed for the user's choice:
   - ±1 spin glasses on 2D and 3D tori, at sizes between the known ones (3D: 125 to 216 vertices; 2D: up to Gset's
     800-vertex grids);
   - random d-regular Max-Cut, d = 3 to 8: quantum and quantum-inspired heuristics use it as their standard test, and
     exact optima are their reference;
   - Borchers' uniform random Max 2-SAT at 100 to 300 variables;
   - global routing on grids, the application behind `routing`: the PB'05 model read off its files, or regions cut
     from the ISPD 2007 and 2008 global routing benchmarks.

   For part 4: maximum independent set on unit-disk graphs, the test problem of neutral-atom quantum optimization
   (Ebadi et al. 2022). A summary on the standard evaluation sets stays, since reviewers expect one.
2. **Classes where the constraints matter, with the theorem (C36).** Synthetic families:
   - random d-regular graphs (d = 3 to 8) up to the sizes where MaxCDCL stops within the hour;
   - their ±1 signed versions;
   - 2D and 3D toroidal lattices;
   - G(n, p) with a sweep over density;
   - graphs with many vertices of low degree.

   Measured: solved, the time against MaxCDCL, the share of conflicts in branches the constraints cut (C20's screen),
   and on small graphs the models left against the bound (section 1).

   **How our generated instances are made** (`tools/gen.py`, written in T03 on 2 Nov; the user asked on 20 Nov):
   - The graphs come from standard models: G(n, p) (Erdős–Rényi, Gilbert 1959); random d-regular graphs by the
     pairing model with rejection and restarts, close to Steger and Wormald (1999) and nearly uniform; a stochastic
     block model with two blocks (Holland, Laskey and Leinhardt 1983). Max-Cut uses unit weights, two clauses per edge.
   - `gnp` is Max 2-SAT with one clause of random signs per edge of G(n, p): the usual random 2-SAT construction,
     with at most one clause per pair of variables.
   - `unbiased`, `biased` and `random_support` are the models of the paper's random-model section
     (`scripts/verify_dense_max2sat_random_models.py`, copied from the paper repository). They are not standard
     models of the literature.
   - Our own choices: which classes, sizes, degrees and seeds, made during development, partly where MaxACDC gained;
     and the block model's parameters (0.05 inside a block, 0.2 across, which plants a large cut).
   - Borchers' instances, which we downloaded, come from `mwff.c`, the classic random k-SAT generator.
3. **Classes where they don't help, with little harm (C37).** The unweighted families of the MaxSAT Evaluation on disk
   (`drmx-atmostk`, `drmx-cryptogen`, `frb`, `kbtree`, `logic-synthesis`, `max-realizability`, `maxclique`,
   `maxone`, `ramsey`, `routing`, `wqueens`, and the rest of `maxcut`): MaxACDC against MaxCDCL, instances solved and
   the spread of the time ratios. The budget is the mechanism that bounds the harm. This part and part 1 are also the
   plan's held-out evaluation (the order of work, item 3).

   **Why they don't help there** (20 Nov; the user: "It appears constraints become redundant when there are other active
   kinds of pruning... unit propagations from hard clauses, or pruning due to lower and upper bounds reasoning"). The
   constraints add a third kind of pruning, dominance by a single flip. They save work only on the branches that the
   other two leave open until a constraint can act. On Max-Cut the other pruning is the bound: these formulas have no
   hard clauses, and 92 to 99.8% of MaxCDCL's conflicts are bound conflicts (C20's trails). The bound gets stronger as
   the upper bound tightens. On `pm1s_100.9`, 67% of MaxCDCL's conflicts under the upper bound 138 lie in branches that
   a constraint cuts, and 0.4% under the optimum 131 (C35, `notes/results.md`). The evidence is the share of MaxCDCL's
   conflicts in branches that a constraint cuts: low where the constraints don't help.
4. **Applications outside the benchmark sets** (a bonus; C38).
   - Exact Max-Cut of random 3- and 4-regular graphs, the test bed of QAOA and of other quantum and heuristic methods.
   - The frustration index of signed networks (the fewest edges whose removal leaves the network balanced): unweighted
     signed Max-Cut on sparse real networks, such as the SNAP signed networks (a download, on the user's yes).
   - Ground states of ±J spin glasses on lattices and on the hardware graphs of quantum annealers.

   Weighted applications, such as segmentation on grid models, would need a weighted MaxACDC.


## 3. What we observed about MaxACDC, and the predictor designed from it (C39, C49)

The user, 25 Nov: "we don't really have a rule for the predictor. The new runs can give us some more observations to
analyze. We should in fact present this in a section in the paper, what we observed about MaxACDC and how we designed a
predictor from these observations." The goal it serves, the user's words the same day: "Never be much worse than MaxCDCL,
win whenever you can." For inputs containing hard clauses, we propose starting with plain MaxCDCL and observing
candidate constraints while they are dormant. A model would combine these observations with formula and search
features to decide whether to activate the constraints in the same run. The cost of observing them and the gain
from activating them both count toward the one-hour limit. [Trial design](c39_design.md)

**The section, in three steps.**
1. *The observations.* Per instance, both configurations' outcomes (MaxCDCL, and MaxACDC with the constraints from the
   start) and the trial's measures from the first minute: the conflict share, the probes and how they ended, the levels
   saved, the constraints written. Sources so far: C39's calibration (50 Max-Cut instances, 20 Nov), C35's hour runs, C49's
   gains check (57 instances chosen for their gains). The sample for the rule (the user, 25 Nov): "a diverse set of
   easier but not too easy instances", run with (W)MaxCDCL, (W)MaxACDC and the trial.
2. *The predictor for mixed formulas.* At a root restart with an incumbent, compare two continuations from the same
   observed state. One continues plain and the other activates the collected constraints. The difference in their
   remaining solve costs supplies the training label. The pilot runs above establish the costs of choosing a solver
   at startup. These paired continuations would measure the value of switching during search. Evaluate the rule on
   held-out families and include the observation time in the one-hour limit. [Selector design](solver_selection.md)
3. *The finished solver against MaxCDCL* on the evaluation's instances (C49 with the switch).

**What the observations show so far** (each with its source in `notes/results.md`):
- Gains on some classes: 6-regular spin glasses 0.58 of MaxCDCL's time, Biq Mac's Ising set 0.70, `mpe` networks 0.50
  (C49's gains check, 23 Nov).
- No gain on the `maxcut-140-630` graphs: MaxCDCL solved 8 of 20 in an hour, MaxACDC 6 (C35); F1 adds 9 more. There
  92 to 99.8% of MaxCDCL's conflicts are bound conflicts, which leave the constraints little to cut (C20, part 3 above).
- Where the encoder writes few or no constraints, nothing to decide: 6 to 8 on the DIMACS clique graphs, on the 32 open
  `optimizing-bdds` instances only 13 to 319 constraints, each a single clause, at most 0.05% of the clauses (C49's sample, stage 1).
- Where they apply: on a draw of up to 6 solved instances from each of 153 families, the encoder writes constraints on
  700 of 852, in 143 families; some with a counting form on 59 in 13 families, on the rest every constraint a single clause
  (C49's sample, stage 1), as on the `mpe` networks, which gain.
- The cost: a conflict takes 1.02 to 1.35 times as long (C10); on large formulas the encoder adds up to 76% to the
  clauses and the peak memory up to 2.0 times (F1, `SeanSafarpour`).
- The trial's measures so far separate gains from losses only roughly (chance 0.87 to 0.90 on 50 instances), mostly by
  class; at one minute the upper bound is still loose on the `maxcut-140-630` graphs (C39's calibration).
- Seed noise: one run per instance can turn a time ratio around near the limit (`maxcut-140-630-0.7-6`: MaxCDCL 2,506 s
  with seed 1, 1,682 s with the default seed).
- Structural failure modes of lazy dominance constraints in MSE 2026 weighted runs—(1) sparse-soft bit-vector BMO instances (`S / V < 1%`, motivating `-acdc-min-soft-pct=1`) and (2) SAT witness pruning and WalkSAT (`Satttime`) obstruction despite 1.91× faster UNSAT lower-bound proofs on `quantum-circuit` `idx=471` (`a6b7141507`)—are documented in [paper_harmful_constraints.md](paper_harmful_constraints.md).
- **Dual-Role Lazy Dominance** (`df4fe02`, combining constructive primal model polishing `-acdc-lazy-polish` with conflict-gated dual learning `-acdc-lazy-on-conflict`) and the `>1,000×` primal–dual breakthrough on `planning-hplus` (`visitall`, e.g., `idx=69` `3,600 s` TO / `806 s` eager → `3.34 s` OPT) are documented with an 8-way ablation in [paper_dual_role_dominance.md](paper_dual_role_dominance.md).

Every batch of runs needs the user's go, with its time.
