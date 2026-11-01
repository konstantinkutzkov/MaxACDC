# Handoff: from the theory paper to a practical solver

Written on 31 October 2026, at the end of the theory phase. The arXiv paper is
`paper/dense_max2sat_arxiv.tex`. This note is the starting point for the
practical work.

## Goal

Turn the pruning constraints into practical speed-ups for exact Max 2-SAT and
Max-Cut, and later for weighted instances and general Max-SAT. Combine them with
heuristics and with techniques from (Max-)SAT solvers.

Success is measured, not proved. Count solved instances, running time and search
nodes on public benchmark sets, against baseline solvers. The paper's proven
worst-case savings are tiny and are not the yardstick. Its restriction to
explicit input classes does not apply to heuristics either.

One property is never given up: the solver is exact, so it returns an optimum
on every input.

## The pruning constraint, operationally

This is Section 2 of the paper, with Lemma 2.4 as its core.

- **The rule.** Branch on a variable v. In the branch v = 0, keep only
  completions for which v = 0 is strictly better than v = 1:

  C(v): Σ_{u ∈ N(v)} ¬u + Σ_{w ∈ N(¬v)} w ≤ d(¬v) − d₁(v) − 1.

  Here N(v) is the multiset of partners of the literal v in binary clauses.
  d counts all clauses containing a literal, and d₁ counts the unit clauses.
  Symmetrically, C(¬v) restricts the branch v = 1.
- **Implementation.** C(v) is a cardinality constraint over the literals of v's
  neighbors, built in one scan of v's clauses. During search, backtrack as soon
  as it is violated. When its slack reaches 0, propagate: every remaining
  literal in it must be false.
- **Which branch gets it** (Section 2.3). The effective gap
  g = d₂(v) − d₂(¬v) + 2(d₁(v) − d₁(¬v)), computed in the current residual
  formula, picks the preferred literal: v if g ≥ 0, otherwise ¬v. The constraint
  of the preferred literal goes to the branch of the nonpreferred value. The
  order in which the two branches are explored does not matter.
- **Max-Cut.** Without unit clauses, the nonpreferred side of a vertex survives
  only if the vertex ends with fewer neighbors on its own side than on the
  other side. Otherwise moving it gains, and that cut is found in the other
  branch.
- **Accumulation** (Section 2.4). Constraints from successive branching
  variables add up. Lemma 2.5 sums them and cancels complementary literals,
  which can prove infeasibility even when each constraint alone is still
  satisfiable. The paper's algorithms branch on a prefix of the variables. They
  then enumerate only the suffix assignments that satisfy the summed
  constraint (Lemma 2.6).
- **Soundness.** The proofs show that some optimal assignment satisfies every
  constraint on its own branch. Any heuristic change must keep a property of
  this kind: dynamic orders, constraints on both branches, chained pair
  decisions, weights. Known pitfalls, each demonstrated by a script:
  - Strict constraints in both branches cut the optimum when ties occur. The
    preferred branch may only get the non-strict version (see
    `scripts/explore_two_sided.py` and `scripts/explore_imbalance.py`).
  - Chaining pair decisions naively can cut all optima
    (`scripts/explore_pair_chain.py`).

  Cross-check every variant against brute force on small instances, as the
  exploration scripts do.
- **Weights.** In weighted instances the weights become coefficients, so C(v)
  becomes a linear pseudo-Boolean constraint.
- **Longer clauses.** A clause with three or more literals matters for the
  comparison of v only when all its other literals are false. Relaxing this
  gives weaker cardinality constraints for general Max-SAT (paper, Section 8).
  Clauses shorten during branching, so these constraints get stronger deeper in
  the tree.

## Existing exploration scripts (`scripts/`)

The scripts are Python and mostly use only the standard library. They run on
small instances, check soundness exactly against brute force, and estimate tree
sizes on random formulas by population splitting. Treat their numbers as
hypotheses to re-measure in a real implementation, with exact node counts and
wall-clock time. The derivations behind them are in the October notes in
`notes/`, starting with `max2sat_results_and_ideas.tex`.

| Script | What it explores |
|---|---|
| `explore_extended_rule.py` | the pruned-branch rule with nested constraints, domination and unit clauses: soundness and tree sizes |
| `explore_sum_rule.py` | variable selection (random order, or branching inside the active constraint most likely to be violated) and the sum check |
| `explore_two_sided.py`, `explore_imbalance.py` | constraints in one branch or in both; the tie rule |
| `explore_random_sides.py` | the strict constraint on a randomly chosen side |
| `explore_conditional_dominance.py` | joint cuts from LP multipliers, verified in exact arithmetic (needs scipy) |
| `explore_soft_count.py`, `explore_clause_weights.py` | measures for adaptive branching with learned constraints |
| `explore_late_detection.py` | when domination and pruning start to act on dense balanced instances |
| `explore_pair_chain.py` | the soundness pitfall of chained pair decisions |

## Solver techniques worth checking

These are pointers to verify, not a literature review.

- **Max-SAT branch and bound.** MaxSatz and its successors, such as ahmaxsat,
  use lower bounds from disjoint inconsistent subsets found by unit
  propagation, failed-literal detection, and Max-SAT inference rules. They were
  among the strongest solvers in the random and crafted categories of the
  MaxSAT Evaluations. That makes them the natural baseline, and possibly the
  natural host for our constraints.
- **Incumbents.** Local search (SATLike, NuWLS) gives a good starting solution,
  so bounding prunes from the start.
- **Constraint propagation.** Cardinality and pseudo-Boolean constraints can be
  propagated with counters or watched literals, as in pseudo-Boolean solvers
  such as RoundingSat and Sat4j.
- **Max-Cut and QUBO.** Our constraint is the single-flip local optimality
  condition. Related work: persistency and roof duality (Hammer, Hansen,
  Simeone); QUBO preprocessing (Boros, Hammer and coauthors); exact
  SDP-based branch and bound (Biq Mac, BiqCrunch); heuristics such as the
  Burer–Monteiro–Zhang rank-two relaxation and breakout local search.
- **Dominance breaking.** In constraint programming (for example Chu and
  Stuckey, CP 2012), our constraints are dominance-breaking constraints for
  single flips. Check whether such constraints were used before in Max-SAT
  branch and bound. This matters for the solver design and for related work.
- **Preprocessing and baselines.** MaxPre for preprocessing; the complete
  solvers RC2 and MaxHS as baselines on the application families.

## Data

`data/README.md` lists the instance sets with links, sizes and a download
order. Nothing has been downloaded yet. Start with small sets with known
optima: Biq Mac (Ising and random), Gset, and Borchers–Furman. Then move to the
MaxSAT Evaluation families with short clauses.

## Suggested first steps

1. **Baseline.** Write a plain exact branch and bound for weighted Max 2-SAT in
   a compiled language. Give it incremental scores, unit propagation of hard
   constraints, a local-search incumbent and a simple bound. Verify it against
   brute force and known optima.
2. **Constraints.** Add the pruning constraints as counters with propagation.
   Measure nodes and time on the Biq Mac Ising instances and on random
   Max 2-SAT.
3. **Heuristics.** Add the sum check and the branching heuristics (gap-based or
   MaxSatz-style). Put each change behind a switch, so that it can be measured
   on its own.
4. **Comparison.** Compare with baselines on the same machine: a MaxSatz-family
   solver, RC2 or MaxHS, and possibly a MIP solver on the QUBO form.

## What the theory gives

The paper proves exponential savings for four classes:
- formulas with many biased variables;
- semirandom formulas;
- Max-Cut on regular expanders;
- Max-Cut on block-model graphs.

These are worst-case bounds for deliberately simple algorithms, and they say
little about constants. The Lean artifact in `lean/` checks soundness and the
node bounds of exactly those algorithms. It is a reference for which rule
variants are sound.
