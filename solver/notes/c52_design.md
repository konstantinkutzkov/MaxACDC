# C52 design: our constraints after MaxCDCL's preprocessing (27 November)

## What the user intended

The user, 27 Nov:

> 1. Run all MaxCDCL simplifications the way they are
> 2. Add constraints based on the simplified formula, at this point MaxACDC sees just a new Max SAT instance, it doesn't know anything about the original formula
> 3. Run simplifications again after adding clauses from our constraints according to the budget. If many of the new constraint clauses are eliminated, we can then add more constraint clauses and so on. (The last iterative step for adding more and more constraint clauses after eliminating some of the existing ones is actually new but it anyway unlikely that it will be ever used.)
>
> But it appears we are not doing the above? This can lead to other issues as well

## What MaxACDC does now

From the code (`simp/Main.cc`, `core/Solver.cc`: `initialization`, `addHardClausesForSoftClauses`; `core/EliminateVars.cc`):

1. **MaxCDCL's first simplification** (`Main.cc`: `setFrozenVars`, then `SimpSolver::eliminate`). Variables that occur in soft clauses are frozen; only variables of hard clauses alone can be eliminated. On `railway-timetabling` every variable has a unit soft clause, so nothing is eliminated (36,086 to 34,569 clauses; "No. effective iterative eliminations: 0").
2. **Our encoder** (`encInit`, at the start of `addHardClausesForSoftClauses`) computes the constraints from the hard and soft clauses as they are after step 1, within the budget (k times those hard and soft clauses), and writes them as hard clauses and units. Then MaxCDCL turns the soft clauses into soft literals: a unit soft clause gives its literal, a non-unit one a new variable with hard clauses.
3. **MaxCDCL's MaxSAT preprocessing**: complementary soft literals, conflict sets and the derived cost (`railway-timetabling`: 6,065 soft literals go into the derived cost, and their variables become ordinary), then `eliminate`: backward subsumption, equivalent literals, bounded variable elimination in three rounds, fixings at the root. On `railway-timetabling` alone this takes 48,972 clauses to 13,959.
4. The search.

So step 1 of the intended order is done only for MaxCDCL's first simplification. Its main simplification (3) never runs on the formula without our clauses. `maxacdc/FORK.md` says the encoder runs "after MaxCDCL's preprocessing"; that meant step 1 only.

## The issues of the current order

- **The changed elimination.** On `railway-timetabling` MaxCDCL's elimination ends at 26,228 clauses instead of 13,959; its first round eliminates 3,842 variables instead of 7,342 (`notes/results.md`, 27 Nov, the diagnostic build).
- **The budget counts against the wrong formula.** It is k times the hard and soft clauses after step 1, not of the formula the search runs on. On `railway-timetabling` that is 2 × (34,569 + 10,555), about 90,000 clauses, against 13,959 clauses in the search's formula (there the budget kept all 6,741 constraints, so it did not bind). The non-strict constraints have a second budget of the same size.
- **Constraints on what MaxCDCL then removes.** Constraints for variables it eliminates or fixes afterwards, escapes from hard clauses it removes, and the encoder's time on the larger formula.
- **MaxCDCL's own MaxSAT preprocessing changes.** Its conflict sets (`railway-timetabling`: 56 instead of 54), equivalent literals (1,965 instead of none) and fixings (2,103 instead of none) come out differently with our clauses.

## Why the encoder sits there, and what that does not prevent

Our constraints take their terms from soft clauses of any length (Lemma 2.4′); Max-Cut's binary soft clauses give the counting constraints behind the spin-glass gains. The encoder was put before the soft literals exist because MaxCDCL then stores each non-unit soft clause C as a new soft literal p. But it stores p as a full definition, p ≡ C: the hard clause (C ∨ ¬p) and (p ∨ ¬l) for each literal l of C (`createHardClausesFromLits`). So the simplified formula is still the same MaxSAT problem, and each soft clause can be read back from its definition as long as MaxCDCL's simplification leaves the definition intact. On the `pm1s` graphs it does: MaxCDCL's formula at the search's start has 2,970 clauses for 990 soft literals, exactly the three clauses of each definition (the user, 27 Nov: "We still have a Max SAT formula, the same counting constraints that would survive should be present in the formula"; an earlier version of this note said the counting constraints would be lost, which holds only if the encoder took the soft literals at face value).

## Options

**A. Encode on MaxCDCL's preprocessed formula** (the intended order literally). After step 3, read the instance: the remaining hard clauses, and as soft clauses each soft literal's clause C where its definition p ≡ C is intact, the soft literal itself (a unit soft clause) otherwise. Compute the constraints from that; the budget against that formula; then MaxCDCL's simplification again; refill while the budget has room.
- For: MaxCDCL's own preprocessing is untouched; the constraints come from the formula the search runs on, with the same counting constraints where the soft clauses survive; the budget is measured on the search's formula; no translation of constraints.
- Against: the read-back of the soft clauses to write; where MaxCDCL's elimination or merges have changed a definition, that soft clause counts as its unit soft literal, which gives weaker constraints there (still valid: the instance read is the same MaxSAT problem).

**B. Compute as now, write after MaxCDCL's preprocessing.** Compute the constraints from the original soft clauses at the current point, but hold them in the encoder's buffer. MaxCDCL runs steps 2 and 3 alone. Then translate what survives: drop a constraint with an eliminated variable, substitute merged literals, simplify by the fixed ones, and keep within the budget measured on the preprocessed formula. Then MaxCDCL's simplification again, and the refill from the held-back candidates.
- For: keeps the counting constraints and MaxCDCL's own preprocessing; the budget is measured on the search's formula; the refill fits.
- Against: the constraints are computed on the earlier formula and dropped where their variables went (on `railway-timetabling` MaxCDCL eliminates 8,827 variables); translation code to write (eliminated variables, merges, fixed literals, the derived cost).

**C. Keep the order, add a guard.** Run MaxCDCL's step 3 on a copy without our clauses, compare, and leave ours out when its own clauses grow.
- For: a small change.
- Against: step 3 twice (start-up time); it decides on size, not on value.

**Recommendation (27 Nov, after the correction): A**, the intended order. B only if the read-back proves fragile on many instances.

## Option A in detail (27 Nov; the user: "yes")

### Where the encoder runs

In `initialization()` (`core/Solver.cc`), at one point: after MaxCDCL's `eliminate()` and its bookkeeping of the soft literals (the lists `allSoftLits`, `unitSoftLits`, `nonUnitSoftLits`, `allSoftLitsForCardC` filtered by the level-0 assignment; the satisfied and falsified ones counted), and before the loop that saves the clauses for the opening's rebuilds (`savedClauseLits`, `savedClauseAcdc`). The steps there:

1. **Read the instance** (below): the hard clauses H and the soft clauses S.
2. **Compute and write our constraints** from H and S with the encoder as it is (its rounds of units and pure literals, the escape tests, the gate, the order, the budget, the forms, the inlining), the budget now k times the clauses of H and S.
3. **`staticNbVars = nVars()` again.** MaxCDCL sets it before its elimination and treats every variable from it on as its own dynamic variable: `cancelUntilBeginning` resets them and takes them out of the decisions. Our auxiliary variables must stay below it.
4. **MaxCDCL's simplification again**: `eliminate()` (subsumption, equivalent literals, bounded variable elimination; our auxiliary variables stay out of it as now, `encIsAux`), then the bookkeeping of the soft literals again (one function for both calls).
5. **Refill** (`-acdc-refill=<rounds>`, default 0 at first): while our clauses alive are under the budget and variables without a written constraint remain, steps 1 to 4 again for those variables. The first runs only record the room left, to see whether it would ever act.
6. The save loop and the rest as now. MaxCDCL's own records made before (its conflict sets and derived cost, the implications of the soft literals) stay as they are: adding clauses keeps them valid.

The current place (in `addHardClausesForSoftClauses`) stays as the default until the evaluation; the new place is the switch `-acdc-encode-after` (working name), which needs `-acdc-encode` and refuses `-acdc-trial`.

### Reading the instance

MaxCDCL's search solves: the hard clauses it holds, and as soft clauses the literals in `allSoftLits` (plus its constant costs). The encoder reads exactly that problem, with the soft clauses read back where possible:

- **A soft literal p from a non-unit soft clause** (`createHardClausesFromLits`) reads back as its clause C when its definition is intact: exactly one clause holds ¬p, (C ∨ ¬p); p occurs elsewhere only in (p ∨ ¬l) for each literal l of C, all present; no literal of C is fixed (MaxCDCL's simplification removes fixed literals from clauses, so C is read as it is now). Then S gets C, and the definition's clauses leave H.
- **Any other soft literal** (a unit soft clause; a definition that elimination or merges have changed; a soft literal of MaxCDCL's own) is the unit soft clause (p), and the clauses it occurs in stay in H.
- **H** is every other clause MaxCDCL holds, under the level-0 assignment. Eliminated and merged-away variables occur in no clause and get no constraint, as now.

Why this is sound: the problem read has the same optima as MaxCDCL's (p ≡ C, and an intact p occurs nowhere else, so p can always take C's value), so a constraint that keeps an optimum of it (Lemma 3.1) keeps an optimum of MaxCDCL's problem, hence of the instance. The escape tests propagate over all of MaxCDCL's clauses, definitions included; definitions only name C, so a rest they refute is refuted by H.

Records in the line `c acdc-encode {...}`: the soft literals read back, read as units, and why (unit soft clause, changed definition, other); the clauses of H and S; the room left after step 4.

### Expected effect on the two known cases

- `railway-timetabling`: every soft clause is unit, so S is the 4,490 soft literals and H the 13,959 clauses of MaxCDCL alone; the budget is 2 × 18,449 instead of about 2 × 45,000.
- The `pm1s` graphs: MaxCDCL's formula at the search's start is the 990 definitions (2,970 clauses), all intact, so S is the 990 original soft clauses and H is empty, as now; the same constraints should come out.

### Checks (each on the user's go)

1. Without the switch, the same search as the current build (status, conflicts, decisions, propagations, ticks, optimum) on the identity set; the gate.
2. `railway-timetabling` with the switch: the formula when our clauses enter is MaxCDCL alone's at its search start (13,959 clauses, 4,490 soft literals); what the second simplification does (a diagnostic build with `printElimVarsData`, as on 27 Nov).
3. The read-back: on the `pm1s` graphs and the spin glasses the constraints by form and the clauses written equal the current mode's; over the census sample's encoder checks (3 s each), the share of soft literals read back by family.
4. Safety: the fuzz configurations with the switch (`tools/fuzz_configs_maxacdc.txt`), the regressions, every answer the known optimum, every model checked; the gate.
5. The encoder's time and peak memory against the current mode on the largest instances (`SeanSafarpour`, `circuit-debugging`, `phylogenetic-trees`).
6. Then the experiment: the pairs on the instances with known outcomes, three seeds, the new place against the current one and MaxCDCL.

### Risks

- MaxCDCL's state after its elimination has many parts (the saved copy, `staticNbVars`, the soft-literal lists, the implications, the equivalences); a missed one shows in checks 1, 2 and 4.
- The second simplification can still merge and fix with our clauses, as on `railway-timetabling`; but it starts from MaxCDCL's own fixpoint, so it cannot leave clauses that MaxCDCL alone would have removed; it changes MaxCDCL's clauses only through ours (merges, resolvents with our clauses).
- Where MaxCDCL's elimination changes definitions, constraints are weaker there (check 3 measures how often).
- MaxCDCL's elimination runs twice: more start-up time on large formulas (check 5).

## Safety

Any subset of the constraints keeps an optimal solution (Lemma 3.1), so dropping is safe. A constraint that is valid for the original formula, added to the preprocessed one: the preprocessed formula's clauses are original clauses or follow from them (resolvents, substitutions of literals the original formula makes equivalent), and soft-literal variables are never eliminated. So an optimal solution that satisfies the constraint, restricted to the remaining variables, satisfies the preprocessed formula and the constraint with the same cost, as long as all the constraint's variables remain (merged ones substituted). Soft literals that MaxCDCL moves into the derived cost need a rule; to be worked out.

## Checks and experiments (each on the user's go)

1. `railway-timetabling`: MaxCDCL's formula when our clauses enter is its own (13,959 clauses), and its formula at the search's start no larger than that plus ours.
2. The identity checks without the switch, the safety checks (every answer the known optimum, every model checked) and the gate.
3. The pairs on the instances with known outcomes, three seeds, against the current order.

## Results (27 Nov)

Checks 1 to 4 passed (`notes/results.md`, 27 Nov). Running times on 12 instances with three seeds: over the 12 the new place is about even with the current one (1.03 against 1.04 times MaxCDCL, geometric means). It removes the losses of `tpr` (1.47 to 0.90) and `bcp` (1.12 to 0.89) and shrinks two more, leaves `railway-timetabling` unchanged (1.66 to 1.63), and turns `circuit-debugging`'s gain into a loss (0.57 to 1.31): there our units, set before MaxCDCL's simplification, made that simplification much cheaper.

**A next option (not decided):** our units before MaxCDCL's simplification, as at the current place, and the other clauses after it, as at the new place. It would keep what shortens MaxCDCL's start and leave its simplification of the rest alone.
