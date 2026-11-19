# C33, step 1: the non-strict constraint on the preferred value

Written on 19 November 2026 (the user: "Let us look at C33 then"; then "yes, start the design"). This is the
design, without runs and without changes to the solver. The numbers come from
`tools/analysis/c33_nonstrict.py`, which reads the instances and C20's recorded trails only.

## 1. The constraint

Lemma 2.4′ gives each variable v, with its preferred literal ℓ_v (the fork's orientation), the constraint C(ℓ_v)
on the branch ℓ_v = 0: there, setting v to ℓ_v must falsify a hard clause or satisfy strictly fewer soft
clauses. The C20 report's principle (§2.4: reject a value when another one is feasible and better, in one order
for all variables) also gives a constraint on the other branch, ℓ_v = 1, in non-strict form:

    C′(v):  ¬ℓ_v  ∨  (some escape holds)  ∨  Σ_{(¬ℓ_v ∨ D)} [D = 0]  +  Σ_{(ℓ_v ∨ E)} [E = 1]  ≤  d(ℓ_v) − d₁(¬ℓ_v)

The sums run over the soft clauses, d(ℓ_v) counts the soft clauses that contain ℓ_v, and d₁(¬ℓ_v) counts the
soft unit clauses (¬ℓ_v). An escape is a hard clause (ℓ_v ∨ R) with R false: setting v to ¬ℓ_v would falsify it.
C′(v) says: on the branch ℓ_v = 1, setting v to ¬ℓ_v does not satisfy strictly more soft clauses, unless that
would falsify a hard clause. Its terms, weights and escapes are those of C(¬ℓ_v). Only the bound differs:
C(¬ℓ_v), the strict form, has the bound d(ℓ_v) − d₁(¬ℓ_v) − 1.

*Derivation*, as in `notes/practical_design_notes.md` §1, with x = ¬ℓ_v. With the other variables fixed,
x = 1 satisfies strictly more soft clauses than x = 0 exactly when
d₁(x) + #{(x ∨ D) : D = 0} ≥ d₁(¬x) + #{(¬x ∨ E) : E = 0} + 1. Substituting
#{(¬x ∨ E) : E = 0} = d(¬x) − d₁(¬x) − Σ [E = 1] gives Σ [D = 0] + Σ [E = 1] ≥ d(¬x) − d₁(x) + 1. C′(v) is
its negation, d(¬x) = d(ℓ_v) and d₁(x) = d₁(¬ℓ_v).

**On 4-regular Max-Cut** (ℓ_v = v; each edge gives the soft clauses (v ∨ u) and (¬v ∨ ¬u)), each neighbour u
gives the term u twice and the bound is 4: v = 1 → at most two neighbours at 1. As clauses:
(¬v ∨ ¬a ∨ ¬b ∨ ¬c) for each three neighbours a, b, c, 4 clauses of 4 literals. For comparison, Lemma 2.4′'s
C is v = 0 → at most one neighbour at 0, 6 clauses of 3 literals. With every C and every C′, the vertices at 0
induce isolated vertices and edges, and the vertices at 1 induce paths and cycles.

## 2. Exactness

**Definitions.** F has hard and soft clauses. An assignment is feasible if it satisfies every hard clause. Its
value sat(x) is the number of soft clauses it satisfies, and OPT(F) is the largest value of a feasible
assignment. flip_v(x) is x with v changed. Each constraint belongs to a literal: C(ℓ) restricts the assignments
in which ℓ is false. Each variable v has two:
- **C(ℓ_v), the strict constraint of the preferred literal (Lemma 2.4′).** It excludes x if ℓ_v is false in x,
  flip_v(x) is feasible, and sat(flip_v(x)) ≥ sat(x).
- **C′(v), the non-strict constraint of the non-preferred literal ¬ℓ_v (new).** It excludes x if ℓ_v is true in
  x, flip_v(x) is feasible, and sat(flip_v(x)) > sat(x).

Section 1's clauses say exactly this.
- An escape is the case where flip_v(x) is not feasible. For C′(v) that is a hard clause (ℓ_v ∨ R) with R
  false: the flip makes it false. Hard clauses with ¬ℓ_v become true, and the others do not change.
- The bound compares the soft clauses the flip gains with those it loses.

**Claim.** Adding any set of these constraints keeps the optimum: the largest value of a feasible assignment that
satisfies them is OPT(F).

**Proof.** Among the optimal feasible assignments, take x* with the most variables at their preferred values
(Lemma 3.1's choice; `notes/practical_design_notes.md`).
- **No C′(v) excludes x*.** Otherwise flip_v(x*) would be feasible and satisfy more soft clauses than the
  optimum.
- **No C(ℓ_v) excludes x*.** C(ℓ_v) applies only when ℓ_v is false, so v would be at its non-preferred value in
  x*. Then flip_v(x*) would be feasible and satisfy at least as many soft clauses as x*, so it would be optimal
  too. It would also have one more variable at its preferred value: v itself, with the others unchanged. That
  contradicts the choice of x*.

So x* satisfies every constraint. The constrained optimum is at least sat(x*) = OPT(F), and at most OPT(F),
since constraints only remove assignments. ∎

The rest carries over as for C:
- the selection by budget (any subset);
- clause learning (valid for F with the constraints, whose optimum is OPT(F));
- MaxCDCL's later steps;
- the rounds of `encInit` (C18, step 7c). In a round, C′ adds two kinds of units:
  - a C′ with a negative bound and no escape gives ¬ℓ_v, which is strictly better in every completion and so
    holds in every optimum;
  - a refuted binary escape (ℓ_v ∨ r) gives r, which the hard clauses imply.

  So each round still keeps an optimum with the most preferred values.

A C′ never excludes any optimal assignment, since no single flip of an optimum is strictly cheaper. Only the C's
exclude optima, and x* is always kept.

The strict C(¬ℓ_v) is not exact together with C(ℓ_v). On a tie, the two exclude both an assignment and its
flip. The smallest example is the soft clauses (v) and (¬v) with ℓ_v = v. Both values of v cost 1. C(ℓ_v)
excludes v = 0, and the strict C(¬ℓ_v) would exclude v = 1, so no assignment is left. C′ allows the tie, so
v = 1 stays. PLAN.md says "C(¬ℓ_v) is never used", and `notes/practical_handoff.md` says the preferred branch may
only get the non-strict version. That note names `scripts/explore_two_sided.py` as its check, but the script is
not in the repository.

## 3. The code

- **Switches** (working names, `simp/Main.cc`):
  - `-acdc-nonstrict`, with `-acdc-encode`, default off, adds the C′'s.
  - `-acdc-nonstrict-budget=<k>`, default 0 (all), selects them with their own budget: k times the formula's
    clauses, by the same gate, order and first fit as `-acdc-budget`.

  Separate budgets keep the reference's C's the same, so a comparison with the reference measures the C′'s
  alone. In one pool, the C′'s would displace a third of the reference's C's on the `reg4` graphs at budget 2:
  they are smaller (4 clauses against 6), so the order by size takes them first.
- **`encInit`** (`core/AcdcEncode.cc`): the body of the loop over the variables becomes a function that builds
  the constraint of a literal, strict or non-strict. It is called for ℓ_v (strict, as today) and, with the
  switch, for ¬ℓ_v (non-strict: the bound one higher). Everything after the construction is shared:
  - the pairs u and ¬u among the terms;
  - the void tests: by count, and by an at-least-one clause with the literal swapped;
  - the refuted escapes and their units;
  - the fixed kind: with a negative bound and no escape, the unit ¬ℓ_v;
  - the forms, the writer, the auxiliary variables with their roles, and the last phase of decisions.

  The record `EncC` gets a field for its kind. Its literal stays the one that satisfies it, ¬ℓ_v for C′.
- **`encSelect`** takes the budget as an argument and runs once for the C's and once for the C′'s.
- **Output.**
  - New counters in the `c acdc-encode` line: `ns_built`, `ns_void`, `ns_units`, `ns_kept`, `ns_dropped`,
    `ns_used`.
  - The dump prints a C′ as `c acdc-enc ns <v> <kind> pref <literal> bound <b>`, so the tools that read the
    `c acdc-enc var` lines (`c20_trail.py`) still see only the C's.
  - The `K` lines of `-acdc-use` get the kind; `c20_stats.py` and `c15_use.py` read it.
- **The encoder's test** (`tools/analysis/c18_encode_test.py`) recomputes each C′ with
  `c17_inventory.build` for ¬ℓ_v, with the bound one higher. It checks the same constraints and that the written
  clauses hold exactly when every C and every C′ holds.
- **The gate** (`tools/fuzz_configs_maxacdc.txt`), three new lines:
  - every C and every C′;
  - the reference with the C′'s at a budget of 2 of their own;
  - the C′'s nearly alone, with `-acdc-budget` so small that no C fits.

MaxCDCL's own code does not change.

**Done (19 Nov; the user: "Yes please"; binary `c22f5b4b37b0`).** As above, with two details:
- `encInit` runs a second pass over each variable instead of a separate function, so a `continue` ends the
  pass.
- The non-strict constraints are appended to the list after their selection and written by the same loop.

Checks, without runs on the measuring instances (`maxacdc/FORK.md`):
- Without the switch, the search is the batch binary's on 200 random instances and three small real ones.
- On `reg4-160_s1`, the non-strict constraints are 640 clauses of 4 literals.
- The encoder's test with `--nonstrict` passes on 1,600 random instances and 300 with long hard clauses.

The first gate found a defect of MaxCDCL that the two kinds together expose (`maxacdc/FORK.md`).
- MaxCDCL's own simplification removes each pair of complementary soft clauses and lowers its bounds by one.
  The two kinds of constraint together make such pairs common, because they often make two variables
  equivalent.
- After such removals, a better solution can leave the search at an internal bound of 1 with soft literals
  open. MaxCDCL does not harden them there, and its lookahead fails an assertion.
- Fixed in `d909a7561ef6`: the search hardens them at that point, as MaxCDCL's outer loop does.

## 4. Sizes

Clauses plus auxiliary variables of the smallest exact form, as `encSelect` estimates them, against the
formula's clauses. Budget 2 keeps the C′'s with their own budget. None of these instances has hard clauses,
and no C′ is void or fixed on them.

| instance | formula | every C | every C′ | budget 2 keeps C | budget 2 keeps C′ | terms and bound of C ; C′ (most common) |
|---|---:|---:|---:|---:|---:|---|
| `reg4-190_s2`, `reg4-190_s3` | 760 | 1.50 | 1.00 | 190 of 190 | 190 of 190 | 8, 3 ; 8, 4 |
| `reg4-160_s3`, `reg4-160_s1` | 640 | 1.50 | 1.00 | 160 of 160 | 160 of 160 | 8, 3 ; 8, 4 |
| `random_support-90_s2` | 2,170 | 17.0 | 17.0 | 20 of 90 | 20 of 90 | 25, 9 ; 25, 15 |
| `gnp-d16-120_s1` | 949 | 23.4 | 22.7 | 23 of 120 | 24 of 120 | 17, 7 ; 17, 9 |
| `sbm-140_s1` | 2,516 | 13.9 | 13.6 | 35 of 140 | 35 of 140 | 36, 17 ; 36, 18 |
| `max_cut_60_500_6` | 1,000 | 13.0 | 12.8 | 15 of 60 | 15 of 60 | 38, 18 ; 38, 19 |
| `pm1s_100.1` | 990 | 9.0 | 8.8 | 41 of 100 | 42 of 100 | 18, 8 ; 18, 9 |

On the `reg4` graphs the C′'s are cheap, 1.0 times the formula. On `random_support` their bound is well above
C's (15 of 25 terms against 9), so they need more literals set before they act; on the other classes it is one
or two above.

## 5. The screen on MaxCDCL's recorded search

C20's trails record MaxCDCL's own search: the partial assignment at every conflict. A conflict whose partial
assignment breaks a constraint lies in a branch that the constraint would have cut. Shares of the conflicts, over
the whole run and after the final upper bound. "Kept C" means the reference's C's, by the mirror at budget 2.

| trail | conflicts, after the final UB | kept C | every C′ | C′ and no kept C |
|---|---|---|---|---|
| `reg4-160_s1` | 134,089, 114,126 | 21.2%, 13.5% | 2.1%, 1.6% | 1.2%, 1.1% |
| `sbm-140_s1` | 20,839, 15,846 | 0.1%, 0.1% | 0.3%, 0.3% | 0.2%, 0.3% |
| `gnp-d16-90_s2` | 58,260, 1,104 | 8.7%, 1.4% | 0.9%, 0.8% | 0.2%, 0.8% |
| `random_support-80_s3` | 21,708, 1,350 | 12.8%, 15.6% | 2.2%, 0.0% | 1.3%, 0.0% |
| `max_cut_60_420_6` | 20,580, 7,496 | 2.9%, 0.4% | 2.9%, 0.4% | 1.7%, 0.4% |
| `max_cut_60_500_6` | 32,604, 4,956 | 1.7%, 0.1% | 2.3%, 0.5% | 1.5%, 0.5% |
| `pm1s_100.9` | 37,416, 12,252 | 24.6%, 0.4% | 7.7%, 2.4% | 1.8%, 2.3% |
| `pm1s_100.1`, seeds 1 to 3 | 139,044 to 155,130, 81,807 to 90,655 | 2.7 to 3.8%, 0.7 to 2.5% | 2.9 to 3.2%, 1.4 to 1.8% | 1.6 to 2.1%, 1.3 to 1.5% |

In MaxCDCL's search, the C′'s would cut few conflicts beyond the reference's C's: 0.2 to 2.1%, and 0 to 2.3%
after the final upper bound. On `reg4-160_s1` that is 1.1% after the final upper bound, against 13.5% for the
C's.

This screen probably underestimates C′. MaxACDC's search is not MaxCDCL's: once a vertex and one of its
neighbours are at 0, C sets every other neighbour to 1. So MaxACDC's assignments hold more vertices at 1, and C′
acts on those. The screen that decides needs MaxACDC's own search, and no trail of it exists.

## 6. Next steps (proposed)

1. **A diagnostic run before the code**, on the user's yes. The reference (budget 2) with
   `-acdc-conflict-trail` on `reg4-160_s1` and `reg4-190_s3`, seed 1, at most 180 s each: 6 CPU-minutes. Then
   the same screen on MaxACDC's own search.
   - If, after the final upper bound, C′ would cut about as little as in MaxCDCL's search (1 to 2%), C33 is
     parked again.
   - If it cuts a share of the order of C's in MaxCDCL's search (13.5% on `reg4-160_s1`), the code follows.

   **Done (19 Nov; `notes/results.md`).** In MaxACDC's own search, C′ would cut 6.2% (`reg4-160_s1`) and 6.7%
   (`reg4-190_s3`, 180 s) of the conflicts after the final upper bound. That is 4 to 6 times what MaxCDCL's
   search showed, and about half of C's 13.5% there, so between the two cases. The code is proposed; the user
   decides.
2. The code behind the switches, then the encoder's test and the gate (section 3). **Done (19 Nov).** The gate
   passed on all 12 configurations, both draws, seeds 1 and 2, after the fix of MaxCDCL's hardening at an
   internal bound of 1 (section 3; `maxacdc/FORK.md`).
3. The short check on `reg4-160_s1` and `reg4-190_s3` (minutes): the C′'s kept, their clauses' uses
   (`-acdc-use`), and instructions against the reference. **Done (19 Nov; `notes/results.md`).**
   - Every C′ is used; its clauses force about a third as many literals in the search as C's.
   - `reg4-160_s1`: 0.90 of the reference's instructions.
   - Each conflict costs 8 to 12% more.
4. Runs on C24's five instances against the reference, on the user's go.

## 7. The other ideas of C33 (19 Nov)

- **Pairs (§2.4).** Take a 4-regular graph with every C and every C′. Flipping two adjacent vertices, v at 0 and
  u at 1, changes the cost by 6 − 2·(v's other neighbours at 0) − 2·(u's other neighbours at 1). That is ≥ 0,
  since C allows at most one neighbour of v at 0, and C′ at most two of u at 1. Flipping two adjacent vertices
  on the same side costs more. So pairs only add a tie-break by a fixed order there. Not now.
- **The packing view (§2.5).** With every constraint on a 4-regular graph, MaxACDC already searches exactly the
  packings of single vertices and edges. A gain needs a new bound.
  - The report's clique-cover bound is at least about |E|, which no cut exceeds anyway: a clique holds at most
    two single vertices unless they form a triangle.
  - A useful bound needs an LP-type relaxation inside MaxCDCL.

  Parked.
- **The bound from an independent set (§2.5).** Each unit is an open vertex with two fixed neighbours on
  opposite sides. MaxCDCL's lookahead finds it as a core of two soft clauses from one assumption, for every
  open vertex. Dropped, for C27's reason.
- **Parity (§2.5).** On a 4-regular graph every cost is even, so a bound one below the best cost already
  prunes. It is not about the constraints, and MaxCDCL could use it as well. Left out.
