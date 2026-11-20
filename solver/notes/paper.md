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

   First a scan, MaxCDCL against MaxACDC, to find where the gains show. The new optima need an independent check:
   54 on `reg4-190_s2` by MaxCDCL's default with a much longer limit, or by another exact solver.
2. **Classes where the constraints matter, with the theorem (C36).** Synthetic families:
   - random d-regular graphs (d = 3 to 8) up to the sizes where MaxCDCL stops within the hour;
   - their ±1 signed versions;
   - 2D and 3D toroidal lattices;
   - G(n, p) with a sweep over density;
   - graphs with many vertices of low degree.

   Measured: solved, the time against MaxCDCL, the share of conflicts in branches the constraints cut (C20's screen),
   and on small graphs the models left against the bound (section 1).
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

Every batch of runs needs the user's go, with its time.
