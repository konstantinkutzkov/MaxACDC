# Practical phase: design notes

Written on 2 November 2026. This note records the first design discussion after
`solver/notes/practical_handoff.md` (31 October to 2 November). It collects ideas, not a
plan; the order of work is still open.

Bounds use the maximization view. UB(node) is an upper bound on the number of
clauses that any assignment below the node satisfies, LB is the number of
clauses the incumbent satisfies, and a node is pruned when UB(node) ≤ LB.
Max-SAT solver papers minimize falsified clauses and swap the two names.

## 1. Pruning constraints for clauses of any length

**When a clause matters.** Fix all variables other than v. A clause on v acts
as a unit clause (paper, Section 2.2) when all its other literals are false.
Only such clauses and the real unit clauses decide between v = 0 and v = 1. A
clause (v ∨ D) acts as a unit clause when D is false, and a clause (¬v ∨ E)
when E is false.

**The constraint.** The branch v = 0 needs only the completions in which v = 0
satisfies strictly more clauses than v = 1:

    C(v):  #{(v ∨ D) : D false} + #{(¬v ∨ E) : E true}  ≤  d(¬v) − d₁(v) − 1

Here d(¬v) counts all clauses containing ¬v, and d₁(v) the unit clauses (v).
The terms are [D false] = Π_{d∈D} ¬d and [E true] = 1 − Π_{e∈E} ¬e. For 2-CNF
they reduce to ¬u and w, which is Lemma 2.4. Each clause counts once: replacing
[E true] by the sum of the literals of E overcounts and is unsound.

**Which branch gets it.** Under a uniformly random completion, a clause c acts
as a unit clause with probability 2^{−(|c|−1)}. Hence

    E[gain_v] = 2 (J(v) − J(¬v)),   J(ℓ) = Σ_{clauses c ∋ ℓ} 2^{−|c|},

where J is the Jeroslow–Wang score. For 2-CNF this is the paper's gap:
g = 4 (J(v) − J(¬v)). The literal with the larger score is preferred, and its
constraint goes on the other branch, where its expected slack is
−|E[gain_v]| − 1. Shorter clauses weigh exponentially more, so a literal of
lower degree can be the preferred one. The order in which the two branches are
explored is a separate choice.

**Closeness to domination.** Unit clause domination, d₁(v) ≥ d(¬v), is the
worst case: v = 1 is at least as good for every completion, the bound of C(v)
is negative, and the branch v = 0 is empty. The exact measure of closeness is
the fraction of completions with gain_v ≥ 0, which is the fraction that C(v)
removes. The Jeroslow–Wang difference, the mean of gain_v, is a cheap proxy for
it. It misses ties: when few clauses act as unit clauses, most completions have
gain 0, and the strict constraint removes them on whichever branch it is placed.

**Partial constraints.** Every term of C(v) is nonnegative. A constraint with a
smaller left-hand side and the same bound is therefore implied by C(v), and it
is also sound.
- Any term may be dropped. Long D-terms are the natural candidates: [D false]
  holds with probability only 2^{−|D|}.
- In a term [E true], tracking only a subset E′ ⊆ E is sound, since
  [E′ true] ≤ [E true]. A single literal gives a linear term.
- The bound is still computed from all clauses. d(¬v) counts every clause with
  ¬v, including those whose terms were dropped. Leaving a clause (¬v ∨ E) out
  of the bound as well is unsound. Example: (v ∨ a), (v ∨ b),
  (¬v ∨ e₁ ∨ e₂ ∨ e₃), (¬e₁), (¬e₂), (¬e₃). Here v is preferred, and the
  optimum satisfies all 6 clauses with v = 0, a = b = 1 and all eᵢ = 0. Without
  the long clause, the bound of C(v) becomes −1, the branch v = 0 is discarded,
  and the best assignment with v = 1 satisfies only 5 clauses.
- Tracking only part of D is unsound, since [D′ false] ≥ [D false].
- Dropping long E-terms is sound but costly: [E true] holds with probability
  1 − 2^{−|E|}, so these terms carry most of the constraint's strength.
- What dropping buys. With counters it saves little bookkeeping. A D-event is
  a clause becoming falsified, which the solver detects anyway, and E-events
  show up in the same clause visits. The gain is a simpler constraint. Suppose
  (i) the terms of long clauses (v ∨ D) are dropped and (ii) each E keeps a
  single literal. The result is a cardinality constraint over literals. After
  cancellation, s < 0 is then an exact test, which the clause-event counters
  are not. Example: (v ∨ x), (v ∨ y), (v ∨ z), (¬v ∨ x ∨ y), (¬v ∨ y ∨ z),
  (¬v ∨ x ∨ z). Here v is preferred and C(v) has s = 2. Every completion
  produces at least 3 events, but no single assignment triggers more than 2, so
  the counters see nothing. Keeping x, y and z from the three E's gives
  ¬x + ¬y + ¬z + x + y + z ≤ 2, which cancels to 3 ≤ 2.
- Which literal of E to keep. One option is a literal of a frequent variable
  that will be branched on soon, so that the term fires early. Another is a
  literal that cancels against a D-literal, since each such pair is a
  guaranteed event.

**Linear forms.** Where a linear constraint over literals is needed, for
example for the sum test, [D false] ≥ Σ_{d∈D} ¬d − (|D| − 1) is a sound lower
bound. It is exact unless two literals of D are true. For [E true] the only
linear lower bounds are weak ones, such as a single literal or the average of
the literals.

**Hard clauses (added 5 November).** This extends Lemma 2.4 of the paper to
soft and hard clauses of any length, in the notation of the paper's Section 2:
**v** is a variable, and v, ¬v are its literals. As in Lemma 2.4, the lemma is
stated for a literal v, so C(v) goes to the branch v = 0. D and E are the rests
of soft clauses, as above; [D = 0] is the term [D false], and [E = 1] the term
[E true]. R is the rest of a hard clause, since H is a formula in the paper.

*Setting.*
- F has soft and hard clauses of any length. A soft clause of weight w counts
  as w copies, and the degrees d and d₁ count soft clauses only.
- A complete assignment is feasible if it satisfies every hard clause. Its
  score F(x) is the number of soft clauses it satisfies, and OPT(F) is the
  largest score of a feasible assignment, or −∞ if there is none.
- In a residual formula, the satisfied hard clauses are removed, and the false
  literals are deleted from the other hard clauses.
- The soft clauses containing a literal v are the units (v) and the clauses
  (v ∨ D), where D is the disjunction of the other literals and is nonempty.
  D = 0 means that all literals of D are false. In 2-CNF, D is a single
  literal u ∈ N(v).

With the other variables fixed, equation (1) of the paper becomes

    gain_v = (d₁(v) + #{(v ∨ D) : D = 0}) − (d₁(¬v) + #{(¬v ∨ E) : E = 0}).   (1′)

*Lemma 2.4′ (Pruning constraints with hard clauses).* Let v be a literal of an
unassigned variable of the residual formula F. Write the hard clauses
containing ¬v as (¬v ∨ R), where R is the disjunction of the other literals;
for a hard unit (¬v), R is empty and hence false. Define

    C(v):  Σ_{(v∨D)} [D = 0] + Σ_{(¬v∨E)} [E = 1]
             ≤  d(¬v) − d₁(v) − 1 + (d(v) + 1)·#{(¬v ∨ R) : R = 0},

where the sums range over the soft clauses, and [·] is 1 if the condition
holds and 0 otherwise. Consider an assignment to the other variables of the
clauses that contain **v**.
- If it satisfies C(v), then setting v = 1 falsifies a hard clause, or setting
  v = 0 satisfies strictly more soft clauses than setting v = 1.
- If it violates C(v), then setting v = 1 satisfies at least as many soft
  clauses as setting v = 0, and every hard clause satisfied with v = 0 stays
  satisfied.

Consequently,

    OPT(F) = max( OPT(F[v=1]), OPT(F[v=0] ∧ C(v)) ).

If no hard clause contains ¬v, the bound is d(¬v) − d₁(v) − 1. In 2-CNF,
[u = 0] = ¬u and [w = 1] = w, and C(v) is then exactly equation (2) of the
paper.

*Proof.* Suppose first that some R is false. Then setting v = 1 falsifies
(¬v ∨ R). The bound is at least d(v) + d(¬v) − d₁(v), while the left-hand side
has d(v) − d₁(v) D-terms and at most d(¬v) E-terms, so the assignment
satisfies C(v). Suppose now that every R is true, so that the bound is
d(¬v) − d₁(v) − 1. By (1′), setting v = 0 is strictly better if and only if

    d₁(¬v) + #{(¬v ∨ E) : E = 0}  ≥  d₁(v) + #{(v ∨ D) : D = 0} + 1.

Substituting #{(¬v ∨ E) : E = 0} = d(¬v) − d₁(¬v) − Σ [E = 1] and
#{(v ∨ D) : D = 0} = Σ [D = 0] turns this inequality into C(v), as in
Lemma 2.4. If C(v) is violated, setting v = 1 is therefore at least as good.
It keeps every hard clause satisfied: those containing ¬v are satisfied by
their R, those containing v become satisfied, and the others do not change.
For the identity, every feasible assignment of the branch v = 0 that violates
C(v) is matched by the same assignment with v = 1, which is feasible and at
least as good.

*One optimum for all constraints.* The proofs of Lemmas 3.1 and 4.1 carry over
with one more case. Choose x* as there, among the optimal feasible
assignments, and suppose that x* takes the nonpreferred value at **v**. If
some R is false in x*, then x* satisfies the constraint added at **v**.
Otherwise, changing **v** to its preferred value gives a feasible assignment,
and the argument there applies unchanged. The pruning constraints on the
branch need no such case, since the proofs show directly that x* satisfies
them.

*Special cases.*
- No hard clause contains ¬v: C(v) is the constraint above, and equation (2)
  of the paper in 2-CNF. This includes the case in which neither **v** nor any
  variable of the terms occurs in a hard clause.
- T12 adds C(v) only when no open hard clause at the node contains ¬v, so that
  the last term of the bound is 0, and skips C(v) otherwise.
- T15, orientation: choose the preferred literal so that no open hard clause
  contains its negation.
- T15, big-M: the constraint of the lemma, written with the terms
  (d(v) + 1)·[R = 1] on the left and the bound raised by d(v) + 1 per hard
  clause containing ¬v.

*Where it is weak.* Under an exactly-one constraint, changing any single one
of its variables falsifies a hard clause. For these variables, some R is false
in every feasible assignment of the branch v = 0, so C(v) never excludes one.

**MaxCDCL's extended formula (added 5 November, for MaxACDC).** MaxCDCL does
not search F itself but an extended formula F̂ with the same optimum. This
says what Lemma 2.4′ means there.

*Setting.*
- For each non-unit soft clause c of F, F̂ has a new variable p_c and the hard
  clauses p_c ⇔ c: the clause (¬p_c ∨ c), and (p_c ∨ ¬u) for each literal u of
  c (`createHardClausesFromLits`).
- The soft clauses of F̂ are units: the unit soft clauses of F, and (p_c) for
  each non-unit c. The hard clauses of F̂ are those of F and the definitions.
- Every assignment of the variables of F extends in exactly one way to an
  assignment that satisfies the definitions, and the extension has the same
  score. So OPT(F̂) = OPT(F), and the optimal assignments correspond.

*The flip in F̂.* Changing a variable **v** of F corresponds in F̂ to changing
**v** and setting each p_c, for c containing v or ¬v, to the new value of c.
This move keeps the definitions, so it can falsify only a hard clause of F.

*Lemma 2.4′ in F̂.* Let v be a literal of an unassigned variable of F, and let
d and d₁ count the soft clauses of F. In the branch v = 0, add

    C(v):  Σ_{c=(v∨D)} ¬p_c + Σ_{c=(¬v∨E)} [E = 1]
             ≤  d(¬v) − d₁(v) − 1 + (d(v) + 1)·#{(¬v ∨ R) : R = 0},

where the sums range over the non-unit soft clauses of F, and the hard clauses
(¬v ∨ R) over those of F. Then

    OPT(F̂) = max( OPT(F̂[v=1]), OPT(F̂[v=0] ∧ C(v)) ).

*Proof.* In the branch v = 0, p_c ⇔ D for c = (v ∨ D), so [D = 0] = ¬p_c, and
C(v) is the constraint of Lemma 2.4′. Through the correspondence, it excludes
exactly the extensions of the assignments that Lemma 2.4′ excludes in F, and
the identity follows from the one for F.

*Remarks.*
- For c = (¬v ∨ E), p_c is true in the branch v = 0 and says nothing about E.
  If E is a single literal e, as in Max 2-SAT, the term is the literal e, and
  C(v) is a sum of literals of F̂ at most a bound. For longer E, the term needs
  a new literal for E, or a weaker term such as one literal of E. A weaker
  term is still sound, since the left-hand side only gets smaller.
- The proofs of Lemmas 3.1 and 4.1, as extended above, carry over through the
  same correspondence. The incumbent argument of MaxACDC (PLAN.md, part 2)
  needs one more condition, added 6 November: the flip, with the p_c
  following, must keep the condition β of the learned clause. A true p_c of a
  soft clause that contains ¬v can become false with the flip, and so can
  literals of the cardinality variables that MaxCDCL 2026 adds during the
  search. Such literals are first replaced by their reasons (β′ in PLAN.md).
- The variables p_c get no constraint: they are functions of the variables of
  F, and MaxCDCL never branches on them.
- Applied mechanically to F̂, with single changes of its variables and the
  definitions counted as hard clauses, Lemma 2.4′ is true but much weaker. A
  change of **v** keeps the definitions only if no soft clause changes its
  value, so it excludes only such changes. On toy instances, it excluded on
  average 50% of the feasible branch v = 0 for variables in one soft clause,
  11% for four and 3% for seven or more, where C(v) above excluded 65%, 50%
  and 44%.
- `tools/analysis/c03_lemma_toys.py` checks by brute force, on toy instances
  with hard clauses and soft units, the correspondence, that C(v) in F̂
  excludes exactly the extensions of what Lemma 2.4′ excludes in F, the
  identity, and Lemma 3.1 for random preferred literals. All checks passed on
  200 extended and 200 native instances (5 Nov).

**The constraints in the lookahead (C13, added 11 November).** This says what the lookahead may do with the constraints of the default design, and why its UB-cuts (nodes cut off because their upper bound is not above the incumbent) and the clauses learned from them stay valid. The argument is the one that justifies MaxCDCL's own learned clauses. The single fact taken from MaxCDCL is (M) below. The label "Lemma L" is a placeholder.

*Setting.*
- F̂, its hard clauses H (the clauses of F and the definitions p_c ⇔ c) and its soft units are as above. An assignment is feasible if it satisfies H, its score is the number of soft units it satisfies, and OPT(F̂) = OPT(F). The soft clauses are unweighted, as in the fork.
- The constraints are those of the default design (PLAN.md, part 2). For a variable v with a constraint, with preferred literal ℓ_v, C(ℓ_v) reads: ℓ_v = 1, or Σ_{t ∈ T_v, t true} w_t ≤ b_v. The terms t are literals of variables of F other than v, with integer weights w_t > 0 (equal terms merged, complementary terms cancelled), and b_v ≥ 0 is an integer. K is the set of these constraints. An assignment is admissible if it is feasible and satisfies all of K. By the default design (Lemmas 2.4′ and 3.1), some optimal assignment is admissible, so the best admissible score is OPT(F̂).
- LB is the score of the incumbent. An assignment is improving if it is admissible and its score exceeds LB. MaxCDCL solves F with the constraints added, and every clause of its database is satisfied by every improving assignment: the clauses of H, because they are hard, and the learned ones, by its own invariant.
- The family of C(ℓ_v) is the set of clauses (ℓ_v ∨ ¬t₁ ∨ … ∨ ¬t_k) over the minimal sets {t₁, …, t_k} of terms of total weight above b_v (PLAN.md, C14). Fam(K) is the union over K. Every admissible assignment satisfies every clause of Fam(K): if it sets ℓ_v = 0, its true terms weigh at most b_v, so not all terms of a set of weight above b_v are true.

*(M), taken from MaxCDCL.* Let E be a clause database whose clauses are all satisfied by every improving assignment. Suppose the lookahead and the conflict analysis of MaxCDCL run on E, and every literal they propagate has a reason, a clause of E whose other literals are false and were assigned earlier on the trail. Then the groups of soft units, the UB-cuts, the hardened literals and the learned clauses they produce are satisfied by every improving assignment. This is the property that MaxCDCL's own learning rests on. It was read from the code (`lookahead_`, `lookbackResetTrail`, `analyzeSoftConflict`), and not yet checked against MaxCDCL's paper. Its hypothesis, every clause satisfied by every improving assignment, is wider than "the clauses MaxCDCL learns itself", so it is slightly more than a proof about MaxCDCL's own clauses alone gives. Accepted as the base (the user, 11 Nov): it is the usual assumption that the base solver is correct for databases of lemmas that are valid for the assignments still sought. The constraints enter only through the setting: that some optimum is admissible makes "F with the constraints" an instance with the optimum OPT(F), and (M) is then MaxCDCL's correctness on that instance.

*Lemma L (the constraints in the lookahead).* In the first phase of the lookahead, a constraint C(ℓ_v) may act by one of three rules.
- (K1) ℓ_v is false, the true terms weigh at most b_v, t is an open term, and U is a minimal set of true terms with w(U) + w_t > b_v: derive ¬t.
- (K2) ℓ_v is false and U is a minimal set of true terms with w(U) > b_v: a conflict.
- (K3) ℓ_v is open and U is a minimal set of true terms with w(U) > b_v: derive ℓ_v.

The explanation is the clause (ℓ_v ∨ ¬U ∨ ¬t) in K1 and (ℓ_v ∨ ¬U) in K2 and K3. Then:
- (a) the explanation is a clause of Fam(K), and every admissible assignment satisfies it;
- (b) under the lookahead's assignment it is unit, with the derived literal as the unit literal (K1, K3), or falsified (K2), and its other literals were assigned before the derived literal;
- (c) the lookahead with these rules, whichever rule it tries and however incomplete its propagation, is a run of the unchanged lookahead on E = D ∪ Fam(K), with reasons from E. By (M), its groups, UB-cuts, hardened literals and learned clauses are satisfied by every improving assignment. So no UB-cut removes an improving assignment, and the solver stays exact.

*Proof.*
- (a) Admissibility gives the second part. For the first part: in K2 and K3, a minimal set U of weight above b_v is a minimal set, so (ℓ_v ∨ ¬U) is in the family. In K1, let U′ be all the true terms, so w(U′) ≤ b_v, and let U ⊆ U′ be minimal with w(U) + w_t > b_v; then w(U) ≤ b_v. Put S = U ∪ {t}. Then w(S) > b_v; removing t leaves w(U) ≤ b_v; removing u ∈ U leaves w(U∖u) + w_t ≤ b_v by the minimality of U. So S is a minimal set, and the clause is in the family.
- (b) The terms of U are true, so the literals ¬u are false. ℓ_v is false in K1 and K2 and open in K3, and t is open in K1. The premises are read from the assignment at the moment of the inference, so they precede the derived literal on the trail.
- (c) By (a) and (b), every inference is a unit propagation, or a conflict, over a clause of Fam(K), with that clause as its reason. Which rule is tried, and when, only selects the inference. An omitted inference is an incomplete propagation, which the lookahead tolerates, since its own propagation stops early in places. All clauses of E are satisfied by every improving assignment: those of D by the setting, those of Fam(K) by (a), since improving assignments are admissible. So (M) applies. As for exactness: the search discards only assignments that are not improving, and an improving assignment exists while the incumbent is not optimal, since an optimum is admissible. ∎

*Remarks.*
- Minimality is for strength, not for soundness. A premise set U′ ⊇ U gives a longer clause, implied by the family clause, so (a) holds for it too; the main search's conflict clauses, which list all true terms, are of this kind. A small explanation gives a small group and a general learned clause.
- The counters only decide when a rule is tried. A wrong counter causes a missed or a spurious try, never an invalid inference.
- Way (a) of C14 is the same statement with Fam(K) stored in the database; its correctness is that of (M) on E.
- Not covered by the lemma, and unchanged: the second phase (`furtherLookahead` in `FurtherLA.cc`, which also calls `propagateForLK` and `lookbackResetTrail`, with resets of its own), where the constraints are switched off; and the constraints of eliminated variables, which are not used, as in the main search.
- An inference whose premises were all assigned before the call is not made. Soundness does not need this, since an omitted inference is an incomplete propagation. The analysis of the lookahead needs it: it traces every conflict back to the literals assumed in the call, and a literal that the node alone implies, as a constraint can when the main check has not drawn the consequence (its direction forcing l_v is off with `-acdc-one-way`, and it is armed only in `lPropagate`), reached its branch for a learned unit with the literal already set (found by `tools/diff_fuzz.py`, 11 Nov).
- What the code must meet, to be asserted in a debug mode: every explanation is a minimal premise set, or a superset of one; its terms are true and assigned before the derived literal; at least one premise was assigned in the call; the constraint is not gone; the terms are literals of variables of F, none of them a p_c.

**Renamed and eliminated variables (C16, added 12 November).** Lemma L is stated for constraints over the variables of F. C16 keeps a constraint alive when MaxCDCL replaces one of its variables by an equivalent literal, or eliminates it by resolution, by building a working copy of the constraint from its master; the lemma then has to hold for the working copy. The base is (M), read once more.

*Setting.* At any moment MaxCDCL has replaced some variables of F̂ by literals of other variables (its table `rpr`), eliminated some by resolution, and kept the rest, the live variables. An improving assignment is as before (admissible, score above LB, where LB is the threshold of the try), and it is read on the live variables. What (M) assumes of the database, that its clauses are satisfied by every improving assignment, is read the same way. MaxCDCL's simplifications keep it: it replaces x by r only for an equivalence that holds for the improving assignments, so that α(x) = α(r) for each of them, and a resolution on x keeps, for the other variables, exactly the assignments that extend to x. This is MaxCDCL's correctness under its own simplifications; it is part of what (M) takes from MaxCDCL, and it is the one new reading of it here (to be accepted, as (M) was). Let σ(t) be the representative of the literal t, found by following the table: σ(t) = t for a live literal, and σ is undefined for a variable eliminated by resolution.

*Working constraint.* For the master constraint C(ℓ_v), with terms T_v and bound b_v:
1. If the variable of ℓ_v is eliminated by resolution, there is no working constraint.
2. A term whose variable is eliminated is left out. The other terms, and ℓ_v, are replaced by their representatives, ℓ′ = σ(ℓ_v). The bound stays.
3. Terms that have become one literal merge, adding their weights. Complementary terms u, ¬u of weights w₁ ≥ w₂ become u with weight w₁ − w₂, and the bound is lowered by w₂, as in `pcInit`. A term equal to ℓ′ is dropped. A term equal to ¬ℓ′ is dropped, and its weight is subtracted from the bound.
4. If the bound is now negative, the constraint says that ℓ′ is true, and ℓ′ is fixed. If the weights of all terms sum to at most the bound, the constraint can never act and is dropped.

*Lemma L′.* Every improving assignment, read on the live variables, satisfies every working constraint and makes every literal fixed in step 4 true. So, with K′ the set of working constraints and Fam(K′) their family, over literals of live variables, Lemma L holds for K′ with E = D ∪ Fam(K′), D the current database. The terms and the preferred literals of K′ may be soft literals or p_c.

*Proof.* Let α be improving, and C′ the working constraint of C(ℓ_v). If α satisfies C(ℓ_v), then either α(ℓ_v) = 1, so α(ℓ′) = 1, or the true terms weigh at most b_v. In the second case: a renamed term has the value it had, since α(x) = α(σ(x)); a term left out counts as not satisfied, so the sum can only fall; merged terms have equal values, so their weights add; of u and ¬u exactly one is true, so the pair contributes w₂ + (w₁ − w₂)[u], which is why lowering the bound by w₂ keeps the inequality; a term equal to ℓ′ is false when α(ℓ′) = 0, and a term equal to ¬ℓ′ is true then, which the lowered bound pays. So α satisfies C′. With a negative bound only α(ℓ′) = 1 is left. A constraint that can never act holds. For the family: if α(ℓ′) = 0, its true terms weigh at most b′, so not all terms of a set of weight above b′ are true, and α satisfies the clause. This is (a) of Lemma L. Its (b) uses only the trail, and its (c) only (a), (b) and (M), applied to E; nothing in them depends on whether a literal belongs to F. ∎

*Remarks.*
- Direction. A term that cannot be read is left out, which counts it as not satisfied, and never counted as satisfied. With "at most 1 of t₁, t₂" and t₂ eliminated, "at most 1 of t₁" is implied by the master, and "at most 0 of t₁" is not (t₁ true and t₂ false is allowed). ℓ_v is a disjunct, so the only sound loss for it is the whole constraint.
- The window. A variable that MaxCDCL has recorded as equivalent to another, but not yet replaced, is an ordinary live variable: the search never reads the table (`getRpr` is called by the code for equivalences, and when a model is completed, in `extendEquivLitValue` and `extendModel`). So the working copy changes only when the set of live variables does. For the original variables that happens in three places: `eliminateEqLits_`, `eliminateVar`, and the restore in `cancelUntilBeginning`. The working copy is rebuilt at the end of each of these calls, before the search goes on (that each runs at level 0 is asserted by the rebuild, step 3 of C16).
- The restore. The working copy is built from the master, never from an earlier working copy, so a restored table gives back the constraints it had.
- Soft literals. A soft literal, or a p_c, as a term or as ℓ′ is a literal like any other: a clause that forces it false falsifies a soft clause, which `uncheckedEnqueue` and `uncheckedEnqueueForLK` handle for every `auxiVar`. Today the same happens for the variable of a unit soft clause.
- Static variables. The table never maps a static variable to a dynamic one: where it is written, the dynamic variable is the one replaced, and the dynamic variables (those of the cardinality constraints) are never soft literals, so the preference for a soft literal as representative cannot pick one. A translation that landed on a dynamic variable would be treated as eliminated.
- What the code must meet in the switch-on mode, to be asserted in the debug mode, in place of "the constraint is not gone; the terms are literals of variables of F, none of them a p_c": every literal of a working constraint is a literal of a live, static variable; the working copy equals a fresh translation of its master through the current table; the other conditions of Lemma L hold as before. The present check, `var < nbOrignalVars` for ℓ_v and for the terms, would abort at the first renamed term, so it has to change with the code.
- Fixed literals (C16, step 6, added 12 November). A master with a negative bound says that ℓ_v is true, and a working constraint whose bound has become negative says that ℓ′ is true (step 4). By Lemma L′ every improving assignment makes them true, so they are fixed: set true at level 0, with no clause and no weight added. That is an assignment, as a hard unit clause would make, not a soft unit clause, so we say "fixed", not "unit" (the user, 12 Nov). The masters' literals are fixed at the start, below the point to which the reset after a failed bound try returns, since they hold in every try. ℓ′ is fixed at the rebuild; during the search that is above that point, since ℓ′ holds only while the replacements it comes from hold. For a master, a negative bound is the dominating unit rule of Max-SAT preprocessing: the unit soft clauses of ℓ_v weigh at least as much as all the soft clauses that ℓ_v = 1 can falsify, apart from the pairs (ℓ_v ∨ u), (¬ℓ_v ∨ u), which ℓ_v does not affect. A pure literal is the extreme case. A variable that MaxCDCL's preprocessing has eliminated by resolution before the constraints are built has no constraint at all: it occurs in no soft clause (those variables are frozen), so its "negative bound" says nothing, and its hard clauses are gone, so the flip argument does not apply to it.
- Not covered, unchanged: the second phase, where the constraints are off.

## 2. Representation and propagation

**Counters, not watched literals.** Each constraint keeps two numbers: its
current bound s (the slack) and the number o of its terms that are still open.
- In 2-CNF, assigning a variable lowers s in every constraint that contains the
  literal that became true. It lowers o in every constraint that contains the
  literal that became false.
- For general clauses the counted events are clause events. s drops by 1 when
  the last literal of some D becomes false, or when the first literal of some E
  becomes true.
- If s < 0, there is a conflict. If s ≥ o, the constraint can no longer be
  violated, and the subtree ignores it.
- Propagation: a value that would trigger more than s events at once is
  excluded. In 2-CNF this means that an open literal occurring more than s
  times is forced false; without repeated literals, this happens at s = 0 for
  all open literals at once. For general clauses at s = 0, every D becomes a
  hard clause, and every open literal of an E that is not yet true is forced
  false.

**Why no watching.** The SAT watch scheme needs r − b + 1 watches for "at most
b of these r literals are true", and 2 only for a clause (b = r − 1). With exact
counters, detection is on time, and the constraint's literal list never
changes. Sampled watches with a recount are sound but detect late, and a missed
conflict can cost a whole subtree without admissible assignments. Watching may
pay again if learned constraints such as nogoods are added, since that store
can grow as in CDCL.

**Data structures.** Plain arrays suffice; no hash maps are needed.
- Clause → constraint. Each clause records the constraints it feeds. In 2-CNF a
  binary clause feeds at most one constraint on a path: the constraint of
  whichever of its variables is branched on first. A variable therefore occurs
  in at most as many constraints as it has binary clauses. The counter updates
  run inside the loop that updates the variable's clauses anyway. A clause of
  length k can feed up to k − 1 constraints on a path.
- Constraint → clauses. Each constraint stores the clauses that feed it,
  together with s and o. The list is used at s = 0 and when the constraint is
  removed.
- Constraints live on a stack. C(v) is created on entering the nonpreferred
  branch of v and removed on backtracking out of it. Backtracking restores s
  and o in the loop that restores the clauses.
- Clauses (¬v ∨ E) are satisfied in the branch v = 0 and would normally be
  dropped. They stay tracked while C(v) exists.

## 3. Branching on the assignments a constraint allows

- A constraint with o open literals on distinct variables and slack s admits
  Σ_{j≤s} C(o, j) of the 2^o patterns. For o = 20 and s = 2, that is 211 of
  about a million.
- Branching on that constraint's variables next, with the counters, visits
  exactly these patterns without dead ends. This is the argument of Lemma 2.6
  for a single constraint, so no separate enumeration routine is needed. The
  other constraints still need their counters, since they share these
  variables.
- Rule: branch inside a constraint when o ≥ x·s. About 2^{H(1/x)·o} patterns
  survive, where H is the binary entropy, so the rule pays only for x clearly
  above 2.
- New constraints of balanced variables have x ≈ 2. In Max-Cut, every new
  constraint says that fewer than half of the vertex's neighbors are on its
  side, which again gives x ≈ 2. A constraint gets tighter deeper in the tree
  when its literals come out true, so that is where the rule can fire.
- Related: `scripts/explore_sum_rule.py` tries branching inside the active
  constraint most likely to be violated. For variable selection in general,
  |J(v) − J(¬v)| indicates how strongly a variable's constraint will cut.

## Other conclusions

- **UB under constraints.** Sets of soft clauses that cannot be jointly
  satisfied under the active pruning constraints tighten UB(node). This is
  sound because the optimum that is kept satisfies every constraint on its
  path. The constraints act like hard clauses: one constraint may serve several
  disjoint sets, while each soft clause is used once. Such reasoning is valid
  only below the node where the constraints were created. Example: (v ∨ a),
  (v ∨ b), (¬v ∨ c), (c ∨ e), (c ∨ ¬e). In the branch v = 0,
  C(v): ¬a + ¬b + c ≤ 0 forces a = b = 1 and c = 0. Then (c ∨ e) and (c ∨ ¬e)
  conflict, so UB = 4, while without C(v) UB = 5. There is no detection method
  yet.
- **Dominance, not value.** A violated constraint shows that every completion
  is matched by a single flip of a branched variable into a preferred branch.
  This cut needs neither an incumbent nor a bound, so it works on the part of
  the search that proves optimality. The constraints define the right set
  exactly, but deciding that a node has no completion satisfying all of them is
  a satisfiability problem. Propagation and the sum test catch only some cases.
- **LB side.** A greedy completion guided by the constraints is always a sound
  LB, but it helps only while the incumbent is not optimal. On the small sets
  with known optima, local search before branching probably finds the optimum
  already; this is to be checked in the data. Deprioritized.
- **Summing constraints.** The sum of Lemmas 2.5 and 2.6 is an analysis tool.
  After cancellation it has an exact infeasibility test, so the enumeration has
  no dead ends and the analysis reduces to counting. As a replacement for the
  individual constraints it loses information. The slack is pooled, and no
  single linear inequality keeps "not all equal", which (a ∨ b ∨ c) and
  (¬a ∨ ¬b ∨ ¬c) express together. For infeasibility it is sound but not
  complete: some nonnegative weighting fires exactly when the LP relaxation is
  infeasible, which misses, for example, the four clauses on two variables. In
  a solver the individual constraints are the main mechanism, and the sum is at
  most an extra test over a few constraints that share variables with opposite
  signs.
