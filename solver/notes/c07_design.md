# C07: MaxACDC with weights, the design

Written on 20 November 2026 (the user: "We haven't even considered weighted Max SAT, there are so many instances about
it. Don't we have a ticket about it?"; then "Yes, un-park C07 and write the design"). This is the design, without
runs and without changes to a solver. The sizes in section 3 come from `tools/analysis/c07_sizes.py`, which reads the
instance files only.

## 1. Why

- **The known instances with the structure where the constraints act are mostly weighted.** Biq Mac's Ising set (48
  instances, on disk, with published optima): 2D tori of 100 to 400 vertices and 3D tori of 125 to 343 vertices with
  Gaussian couplings, and 1D chains of 100 to 300 vertices whose couplings fall with distance. Most of MQLib's 3,506
  Max-Cut instances are weighted (C35 could use only the 681 with unit or ±1 weights). Most application families of
  the MaxSAT Evaluations are in the weighted tracks.
- **The prototype saw gains there.** In T18 (4 Nov), AccuSolver with its constraint against AccuSolver without it,
  not against MaxCDCL: better on 31 of the 48 Ising instances and worse on none; on Borchers' weighted Max 2-SAT
  better on 14 of 17, worse on 3.
- **MaxACDC cannot read them.** MaxCDCL 2026, its base, reads unweighted files only (it stops at `weight == 1`). Its
  weighted version, WMaxCDCL 2026, is a separate code base (`external/wmaxcdcl-2026/`), built on 5 Nov (T20).

## 2. The constraints with weights

**Definitions** (as in `notes/c33_design.md`, section 2, with weights). F has hard clauses and soft clauses with
positive integer weights. An assignment is feasible if it satisfies every hard clause. Its value sat(x) is the total
weight of the soft clauses it satisfies; OPT(F) is the largest value of a feasible assignment. flip_v(x) is x with v
changed. Each variable v has its preferred literal ℓ_v and two constraints:
- **C(ℓ_v), the strict one (Lemma 2.4′).** It excludes x if ℓ_v is false in x, flip_v(x) is feasible, and
  sat(flip_v(x)) ≥ sat(x).
- **C′(v), the non-strict one (C33).** It excludes x if ℓ_v is true in x, flip_v(x) is feasible, and
  sat(flip_v(x)) > sat(x).

**Exactness.** C33's proof holds word for word with weighted values. Among the optimal feasible assignments, take x*
with the most variables at their preferred values. No C′(v) excludes x*, since the flip would beat the optimum. No
C(ℓ_v) excludes x*, since the flip would give another optimum with one more variable at its preferred value. So adding
any set of these constraints keeps OPT(F). The theorem of `notes/paper.md` (section 1) holds with weights in the
same way: with both kinds, each variable takes its better value, and the preferred one on a tie.

**As a formula.** The comparison is the one of `notes/c33_design.md`, section 1, with every count of soft clauses
replaced by their total weight. For C′(v):

    ¬ℓ_v  ∨  (some escape holds)  ∨  Σ_{(¬ℓ_v ∨ D)} w·[D = 0]  +  Σ_{(ℓ_v ∨ E)} w·[E = 1]  ≤  W(ℓ_v) − W₁(¬ℓ_v)

W(ℓ) is the total weight of the soft clauses that contain ℓ, and W₁(ℓ) the weight of the soft unit clauses (ℓ). The
strict form has the bound one lower, which is exact because the weights are integers. Equal terms merge and their
weights add; a binary soft clause gives a term of its own weight. With unit weights this is today's constraint.

**On weighted Max-Cut.** An edge {u, v} with coupling J gives the soft clauses (u ∨ v) and (¬u ∨ ¬v), each of weight
J when J > 0, and (u ∨ ¬v) and (¬u ∨ v), each of weight |J|, when J < 0. Flipping v lowers the cost by
2·(the weight of the neighbours that favour the flip) − W_v, where W_v is the sum of |J| over v's edges. In the
formula above each neighbour is one merged term of weight 2|J|, and the bound of C′ is W_v. So:
- C says that on the non-preferred value, the neighbours that favour the flip weigh at most ⌈W_v / 2⌉ − 1;
- C′ says that on the preferred value, they weigh at most ⌊W_v / 2⌋.

With Gaussian couplings ties almost never occur, and the two kinds together say that every vertex sides with the
heavier part of its neighbourhood. A coupling heavier than all of the vertex's other couplings together gives a
clause of two literals: the vertex satisfies that coupling. This matches the weight-based data reduction rules for
Max-Cut, which contract such an edge (attributed to Lange et al. in Ferizovic et al., "Engineering kernelization for
maximum cut", 2020).

## 3. Sizes on the first test set

The plain form writes one clause per minimal set of terms that weighs more than the bound: ℓ_v (or ¬ℓ_v for C′) and
the negations of the set's terms. The minimal sets form an antichain, so a constraint over d terms has at most
C(d, ⌊d/2⌋) of them: 6 at d = 4, 20 at d = 6, 924 at d = 12. Measured on Biq Mac's Ising set, both constraints of
every vertex; on the chains each vertex keeps its 12 heaviest terms with the same bound, which is weaker and still
exact, since the dropped terms only add weight:

| group | files | vertices | neighbours | clauses of the plain form / soft clauses | smallest violating set: 1 / 2 / 3+ terms |
|---|---:|---:|---:|---:|---|
| `t2g10`, `t2g15`, `t2g20` | 9 | 100, 225, 400 | 4 | 1.32 to 1.34 | 33 to 35% / 65 to 67% / 0% |
| `t3g5`, `t3g6`, `t3g7` | 9 | 125, 216, 343 | 6 | 2.20 to 2.25 | 4 to 6% / 79 to 83% / 12 to 15% |
| `ising2.5-100` to `-300` | 15 | 100 to 300 | all, 12 kept | 0.19 to 0.47 | 48 to 52% / 44 to 49% / 3 to 4% |
| `ising3.0-100` to `-300` | 15 | 100 to 300 | all, 12 kept | 0.21 to 0.23 | 67 to 70% / 28 to 32% / 0 to 1% |

- **With Gaussian couplings the constraints act much earlier than with unit weights.** On a 4-regular graph with unit
  weights, C acts once 2 neighbours are set against the vertex and C′ once 3 are (`notes/c33_design.md`, section 1).
  With Gaussian couplings a third of the constraints need 1 neighbour and the rest 2. On 6-regular ±1 spin glasses
  (`t5pm3` and HanLin's) C needs 3 and C′ 4; on the Gaussian 3D tori most need 2.
- **The written clauses are fewer than with unit weights:** 1.3 times the formula's soft clauses on the 2D tori and
  2.2 times on the 3D tori, against 2.5 times on 4-regular unit graphs (6 + 4 clauses per vertex against 4 soft
  clauses) and 5.8 times on 6-regular ±1 graphs (20 + 15 against 6). On the chains, with 12 terms kept, 0.19 to 0.47
  (corrected on 20 Nov: the chains' zero couplings give no clause, as in the conversion).
- So on the Ising set the plain form alone covers every vertex. Wider term sets need another form (section 5).

## 4. Where to implement

MaxACDC's encoder (`maxacdc/code/core/AcdcEncode.cc`, about 1,670 lines) builds the constraints once, after MaxCDCL's
parse-stage simplification and before the search, and writes them as ordinary hard clauses (the call in
`maxacdc/code/core/Solver.cc`, line 6750, inside `addHardClausesForSoftClauses`). Two routes bring it to weights.

**Route A: an external encoder (recommended first).** A Python tool reads the weighted file, builds the constraints
of section 2 with today's selection, and writes them as hard clauses into a copy. WMaxCDCL 2026 runs unchanged on both
files.
- **What it keeps:** both kinds with their escapes, the rounds that fix units, the forms and the selection.
  `tools/analysis/c17_inventory.py` already models the construction in Python for unit weights (`build`, with a
  brute-force self-test), so the tool extends tested code.
- **What it loses:** in MaxACDC the encoder runs after the parse stage, its long clauses are kept out of subsumption,
  and its auxiliary variables are kept out of elimination, decided last and hidden from the v line. Written into the
  file, the clauses meet WMaxCDCL's preprocessing (pure literals, elimination, subsumption), and auxiliary variables
  become ordinary decision variables, as in MaxACDC before C18's step 6: exact, but slower. A wrapper strips them from
  the v line.
- **Why it fits the first test:** the Ising set has no hard clauses, so the parse stage changes nothing there, and
  the plain form needs no auxiliary variables (section 3). On these instances route A writes what a port would write.
- **A bonus:** the file with the constraints is an ordinary weighted formula that any solver can read (section 9).

**Route B: a port into WMaxCDCL.** Needed for formulas with hard clauses, where the constraints should see the
simplified formula, and for the counter forms, whose auxiliary variables should be decided last.
- **The same hook point:** right after `nbOriginalVars = nVars()` in WMaxCDCL's `addHardClausesForSoftClauses`
  (`core/Solver.cc`, line 4980), before the soft clauses are compacted and their weights become per-variable
  weights. The encoder reads the weights from `weightsBckp` (64-bit).
- **Direct counterparts** for most of MaxACDC's hooks: the clause flag kept over restarts, the subsumption exemption
  (a constant replaces MaxCDCL's `fSbsmLimit`), the auxiliary variables kept out of elimination and decided last,
  the use counters, and the flush of the o lines.
- **Different:** the lookahead's control flow, so the hooks of the last decision phase and of C39's probes move.
  WMaxCDCL builds one solver per stage for instances whose weights form levels (BMO hardening), so the switches are
  set per stage, or the encoder is skipped in the hardening stages. MaxACDC's C33 fix of MaxCDCL's hardening at an
  upper bound of 1 has no counterpart, since WMaxCDCL hardens by weight.

**WMaxCDCL in our runner,** for both routes:
- It takes the same switches as MaxCDCL, `-cpu-lim` and `-rnd-seed`, and needs the file as an argument.
- At the CPU limit it prints `c *** INTERRUPTED ***` and exits 1 without an s line, which the runner already reads as
  a timeout.
- It prints its o lines with printf and never flushes them. Through a pipe they arrive in blocks, so the recorded times
  of improved solutions would be wrong. The runner should give it a pseudo-terminal, where each line is flushed.
- Its default build keeps assertions and the final model check on, as MaxACDC's does; `bin/wmaxcdcl` of 5 Nov is that
  build. Both files run on the same binary.
- `-rnd-seed` drives only the lookahead's coin flips; its local search has a fixed seed of its own. On one machine a
  run repeats exactly.

## 5. Forms and selection with weights

**The constraint's parts,** as `AcdcEncode.cc` builds them, and what changes with weights:
- The orientation ℓ_v is the sign of a score over the soft units and binary soft clauses. One-literal terms merge into
  integer weights and complementary ones cancel. A soft clause of three or more literals gives a term of weight 1. The
  bound is d(¬ℓ_v) − d₁(ℓ_v) − 1.
- With weights, the counts in the score and the bound become weight sums, and each long-clause term takes its
  clause's weight (it has no weight field today). Weights and bounds become 64-bit; they are `int` today.
- Correct with integer weights as they are: the cancellation, the division of weights and bound by their gcd, the
  strict − 1, the escapes, the fixed kind and the rounds. Any orientation keeps the optimum; on Max-Cut the score is 0
  for every vertex, so ℓ_v = v.

**Forms.**
- **Plain** (`form_plain`): one clause per minimal violating set, with no auxiliary variables, as strong as the
  constraint. Its size does not depend on the weights' magnitude. But the encoder counts the sets with b + 1
  counters, in time proportional to the terms times b, in both the estimate and the writer, and with Gaussian
  couplings b runs to millions. The count must enumerate the sets instead, by a search over the terms sorted heaviest
  first. With at most 12 terms there are at most 924 sets.
- **Fewer terms, the same bound:** a constraint may drop its lightest terms and keep its bound. The result is weaker
  and still exact. It caps the plain form on wide constraints, as on the chains in section 3.
- **Counter forms** for wide constraints that keep all their terms:
  - The sequential counter (`form_seq`) needs equal weights.
  - The generalized totalizer (`form_gte`; Joshi, Martins and Manquinho 2015) is correct with weights as written, but
    a node holds up to min(b + 1, 2ⁿ) sums, so large weights need a cap.
  - A decision diagram (Eén and Sörensson 2006; Abío et al. 2012) is the other option. WMaxCDCL has an MDD builder
    for its own bound constraint (`mtl/MDD.cc`), which stores the bound as `int`.
  - All of them need auxiliary variables, so they belong to route B.

**Selection.**
- **The delay** is today ⌊b/g⌋ + 1 plus the escapes, with g the gcd of the term weights. That is the size of the
  smallest violating set only for equal weights. With weights it is the smallest k whose k heaviest terms weigh more
  than b, plus the escapes.
- **The gate** drops constraints with a delay above 5, but with `-acdc-gate-hard-only` only on formulas with hard
  clauses. The Ising set has none, so there the constraints are taken by size within the budget.
- **The budget** is first fit within twice the reduced formula's clauses, per kind. On the Ising set every constraint
  fits (section 3: 0.66 to 1.1 times the soft clauses per kind).
- **The order** stays: the delay where the gate is on, then the degree in hard clauses, then the size.
- **Ties** matter less with spread-out weights: with Gaussian couplings the two kinds have the same minimal sets on
  almost every vertex.

## 6. Checks

- **Exactness on random weighted formulas.** `tools/fuzz.py` draws weighted partial Max-k-SAT with hard clauses and
  compares with brute force. For route A, the solver under test is the encoder followed by WMaxCDCL on the written
  file, judged against the original formula; `--max2sat` gives every variable a constraint.
  `tools/analysis/c17_inventory.py selftest` checks the construction itself against brute force.
- **The same constraints as MaxACDC on unweighted formulas.** With `-acdc-encode-dump`, MaxACDC prints its reduced
  formula, its constraints (kind, preferred literal, bound) and every clause it adds. Given the dumped formula, the
  external encoder with unit weights must give the same constraints and clauses of the same meaning;
  `tools/analysis/c18_encode_test.py` already compares clauses by meaning.
- **Optima.** All 48 Ising instances have published maximum cuts (the Biq Mac library, Table 9; `data/sets.csv`). The
  optimal cost in our encoding is the total positive coupling minus the cut: for `t2g20_5555`, 30,594,659 −
  24,838,942 = 5,755,717. Every solved run is checked against it.

## 7. The first test, then more sets

1. **Biq Mac's 48 Ising instances:** WMaxCDCL 2026 on the original file against WMaxCDCL 2026 on the file with the
   constraints, seed 1, 5 minutes each, then an hour on the instances that are hard by C24's rule. The screen takes
   at most 8 CPU-hours, about 1.5 hours with 6 runs at a time.
2. **Borchers' weighted Max 2-SAT and Max 3-SAT** (27, on disk): a sanity check rather than a test, since WMaxCDCL
   solves all of them within 42 s (T20, 5 Nov).
3. **Biq Mac's weighted rudy sets** (on disk): denser graphs, where the constraints should mostly cost (C37's class).
4. **On the user's yes, downloads:** the weighted families of the MaxSAT Evaluations and MQLib's weighted instances,
   chosen by the structure where the constraints act.

## 8. Steps

1. This design.
2. The external encoder (route A): `c17_inventory.py`'s model extended to weights, the plain form and the
   selection, with the checks of section 6.
3. WMaxCDCL in the runner: a pseudo-terminal for its o lines (section 4).
4. The first test (section 7), on the user's go.
5. The port into WMaxCDCL, if the first test shows gains: needed for formulas with hard clauses and for the counter
   forms.

## 9. Open questions for the user

- **The external encoder first, or the port right away?** The recommendation is the encoder first: no change to
  WMaxCDCL, results within days, and a port only if the gains are there.
- **The baselines.** WMaxCDCL 2026 is the natural one, as MaxCDCL is for unweighted formulas. Because the encoder
  writes ordinary hard clauses, it can also feed the core-guided solvers already built here (EvalMaxSAT, UWrMaxSat):
  whether the constraints help them too would be a result of its own.
