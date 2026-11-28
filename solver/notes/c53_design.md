# C53 design: preprocessing as a loop of simplification rules, chosen by expected gain per work (27 November)

## The goal

The user, 27 Nov:

> OK, we should clearly separate preprocessing and search in the paper. Let us now focus on the preprocessing step and try to optimize with the observations we have collected

and then, on a first version of this note that was built around those observations:

> So, we have to design an approach to simplification that iterates different methods, including our constraints. There is apparently no right order but I guess we can do simple checks for rules that would simplify the formula, like unit propagation, pure literal assignment, removing clauses, etc, and apply them iteratively until no rule applies anymore. [...] We need a more general approach like "What would be a cheap first step to simplify most of the formula?" Then we do it and iterate like this until no more simplifications are possible. Our constraints can be used. I guess it is combinatorially hard to obtain the best simplification sequence but we can still design a good heuristic, possibly doing some probing. Maybe some greedy approach that selects the next simplification step based on the ratio of expected gain to invested work.

then "yes, write it up as the C53 design".

Preprocessing is everything before the search's first decision. The paper reports it apart from the search for every solver and run.

## Why: what the order did so far

MaxACDC's preprocessing is a fixed sequence: MaxCDCL's first simplification, our encoder, MaxCDCL's MaxSAT start-up. C52 moved our encoder behind MaxCDCL's start-up, and the results showed that the steps interact and that no single place for our encoder is right:

- A step's output can make a later step much cheaper: on `circuit-debugging` the same MaxCDCL start-up steps take 4.4 s after our encoder and 30 s without it (of MaxCDCL's 72 to 93 s in all; which step, and why, is not known yet).
- Clauses added before a simplification can make it weaker: on `railway-timetabling` our clauses in MaxCDCL's elimination leave 26,153 clauses instead of 13,959; adding them after the elimination removes the losses on `tpr` and `bcp`.
- A step can be dear on a formula another step has changed: our encoder after MaxCDCL's start-up takes 18 s instead of 5 on `circuit-debugging`, mostly in escape tests on soft clauses MaxCDCL rewrote.

A loop that keeps taking the step with the best expected gain for its work handles such interactions without a hand-made order: cheap fixing rules run early and make the others cheaper, and rules that add clauses run when nothing else pays.

## The approach

A set of **rules**. Each rule can:
1. estimate, cheaply, what it would remove (exactly where counting suffices, else by a probe on a sample);
2. run within a work budget;
3. report the work it spent and what it removed.

A **scheduler** repeats: take the rule with the highest expected gain per work; run it; update its record. It stops when no rule's expected gain per work passes a threshold, which includes the fixpoint where no rule applies. Rules that **add** clauses (our constraint clauses) are not simplifications; they run after the loop's fixpoint, on the formula it leaves, and are followed by the cheap rules once more.

Finding the best sequence is a hard combinatorial problem; the scheduler is a greedy heuristic with budgets, defensible because each choice is made on measured or exactly counted gain and work.

## Soundness for MaxSAT

Every rule must keep an optimal solution of the instance, and a model of the reduced formula must extend to an optimal model of the original with its cost accounted:
- Rules on the hard clauses alone keep every solution and its cost, as long as no variable with a soft literal is eliminated or merged away (MaxCDCL already freezes them: `buildElimHeap`'s `!auxiVar(v)`).
- A pure literal of a variable without a soft literal can be set; with a soft literal, only by dominance, which is what Lemma 2.4′'s fixed kind gives.
- Our units and implied literals keep an optimum, not every optimum (Lemma 3.1); every later rule works on the reduced instance, so the chain keeps an optimum.
- Rules that change the objective (MaxCDCL's derived cost: a set of soft literals of which at most one can hold gives its size minus one to a constant) keep the optimal cost.

## The rules (first inventory, from the code)

| rule | what it does | in the code | gain before running | kind |
|---|---|---|---|---|
| unit propagation | literals forced at level 0 | `propagate` | after running (cheap) | simplifies |
| pure literals | a variable without a soft literal whose literal occurs in one sign only | `SimpSolver::setFrozenVars` (mono) | exact, by occurrence counts | simplifies |
| our fixed kind | Lemma 2.4′ with a negative bound and no escape: pure literals of variables with soft literals, dominating unit soft clauses | `encInit` (pass 1) | exact, by occurrence counts | simplifies |
| our implied literals | a two-literal escape refuted by propagation gives a unit | `encInit` (escape tests) | by yield, as C51's phases | simplifies |
| satisfied and subsumed clauses | removal and backward subsumption | `backwardSubsume...` | by the short clauses' counts | simplifies |
| equivalent literals | cycles of two-literal implications merged | `eliminateEqLits_` | after the cycle search (linear) | simplifies |
| bounded variable elimination | a variable replaced by its resolvents when they are no larger | `eliminate`, `eliminateVar` (and `SimpSolver::eliminate` before the soft literals) | exact per candidate | simplifies |
| clause vivification | original clauses shortened by propagation | `simplifyOriginalClauses` | by yield | simplifies |
| incompatible soft literals | each soft literal probed by propagation; sets of which at most one can hold go into the derived cost, and conflict sets for the search's bounds | `findConflictSoftLits`, `getSoftLitIncompatibilities`, `detectInitConflicts` | by yield | simplifies and prepares the bounds |
| our constraint clauses | the clauses of Lemma 2.4′'s other constraints, within the budget | `encInit` (selection, writing) | none: they add | strengthens |

The incompatible soft literals also prepare MaxCDCL's lower bounds; that rule always runs once, but it can run on a formula the cheap rules have already reduced.

## Gain and work

- **Work** in MaxCDCL's ticks, which every propagation-based rule already counts (`ticks`, `s_ticks`, `lk_ticks`; our escape tests count theirs), and in clause visits for the others. CPU time is recorded for the paper but does not steer the scheduler, so that a run repeats exactly whatever the machine's load (as C39's clock).
- **Gain**: literal occurrences removed, the main cost of propagation, counting a fixed or eliminated variable by its occurrences; for the derived cost, also the units of cost moved to the constant.
- Each call records its work and gain; the scheduler keeps per rule a decayed yield (gain per work) and its last estimate. A rule whose yield falls below the threshold sleeps until the formula has changed by a set share.

## Measured apart from the search

At the search's start, every run prints, MaxCDCL alone included: per rule its calls, work, gain and CPU time; the preprocessing's total CPU time; the formula then (clauses, literal occurrences, variables, soft literals, derived cost). MaxCDCL's fixed sequence is reported in the same terms, so the two solvers' preprocessing can be compared rule by rule.

## The first version

**Step 1: the accounting, with the search unchanged.** MaxCDCL's start-up steps and our encoder's rounds are wrapped as rules that record their work and gain, with the printing above. Checks: the same search as now on the identity set, the gate. Then a measuring run on the instances with known outcomes (C52's 12) and the census instances with long start-ups (`SeanSafarpour`, the `circuit-debugging` instances, `program-disambiguation`, `close-solutions`, `phylogenetic-trees`), stopped at the search's start: which rules pay where, and where the time of `circuit-debugging`'s 30 s goes.

**Step 2: the loop** (a switch, working name `-acdc-preprocess`):
1. the cheap rules (unit propagation, pure literals, our fixed kind, satisfied and subsumed clauses, equivalent literals) until none removes anything;
2. the dearer ones (bounded variable elimination, our implied literals, vivification) each within a budget proportional to the formula's literal occurrences, continuing while its yield passes the threshold (as C51's escape tests); the incompatible soft literals once, after the first fixpoint;
3. back to 1 while 2 changed the formula;
4. at the fixpoint, our constraint clauses within the budget measured on that formula (C52's place and read-back), then the cheap rules once more, without elimination.

Checks as for C52: without the switch the same search; the gate with new fuzz configurations; every answer the known optimum and every model checked. Then the running times of C52's 12 instances on three seeds, preprocessing and search apart, against MaxCDCL and both earlier places.

**Step 3: the greedy choice.** Replace the fixed tiers of step 2 by the choice of the rule with the best expected gain per work, with the tiers as starting estimates; add probing rules (failed literals) if steps 1 and 2 show room.

Each step on the user's go.

## Risks

- **Smaller is not always faster.** On `railway-timetabling` the new place started the search with far fewer soft literals and was not faster. The loop optimises the formula's size as a proxy; the total running time stays the test.
- **MaxCDCL's start-up is one fixed sequence over shared structures** (the soft-literal lists, the implications, the equivalences, the saved copy, `staticNbVars`; C52's lessons). Rules must keep them consistent; the checks of step 1 and the gate catch slips.
- **Rules that change the objective** (the derived cost) and the read-back of our constraints (C52) interact; the first version keeps the derived cost where MaxCDCL computes it.
- **The loop's own cost** on small instances: budgets proportional to the formula's size.

## Related work (references to check before the paper)

SAT solvers schedule their simplifications by effort budgets measured in propagation work and repeat those that succeed (CaDiCaL, Kissat); MaxSAT preprocessors run configurable sequences of techniques to a fixpoint (MaxPre). What would be new here: dominance rules from Lemma 2.4′ as cheap, sound simplifiers inside such a loop, and the split of our constraints into simplifying units and strengthening clauses.

## Step 1's results (27 Nov)

Built, checked and measured (`notes/results.md`, 27 Nov). Summed over 66 instances, MaxCDCL's preprocessing takes 683 s: its first simplification 240, elimination 159, shortening of clauses 159, soft literals 96. Several of its steps spend seconds for little or for a larger formula (the elimination on `circuit-debugging` and `SeanSafarpour`, the first simplification on `planning-bnn`, `overcommitted-scheduling`, `causal-discovery`, the shortening on `oblique-decision-trees`). `circuit-debugging`'s 30 s are its elimination, which our clauses at the current place cut short. Our units shorten MaxCDCL's soft-literal step on `security-weakness-witnesses` (92 to 35 s). Our encoder is the largest single step (278 s).

## Step 2's results (27 Nov)

Built, checked, measured (`notes/results.md`, 27 Nov, two sections). On the 66 instances the loop's preprocessing takes 499 s (MaxCDCL 683, the current place 770) and its formula is 10% smaller than the current place's; MaxCDCL with the loop's rules alone takes 203 s with a formula 23% smaller than MaxCDCL's. On C52's 12 instances, whose preprocessing is 2% of the time, the loop's total is 1.07× MaxCDCL's (current place 1.04×): the rules that cut MaxCDCL's eliminations (no elimination with more literal occurrences, no round after one below 1%) make the search slower on `tpr` (all seeds) and on `circuit-debugging`'s search; the same cut speeds up `program-disambiguation`, where MaxCDCL's first simplification grows the formula. Holding our clauses back drops nearly all of them on `railway-timetabling` (a variable eliminated first) and delays their units on `circuit-debugging`.

**The loop's failure on `circuit-debugging`**: it eliminates 160 variables where MaxCDCL eliminates 224,194. Both of its elimination rules exclude MaxCDCL's third round (`grow` = 2), which does all of them: each adds 2 clauses and about 9 literal occurrences, a loss under the gain measure below. Of MaxCDCL's 27.3 s there, the eliminations take about 4.7 s and subsumption that finds nothing about 20.6 s (`notes/results.md`). The preprocessing must never simplify less than MaxCDCL's; it may only skip work that finds nothing.

For step 3: literal occurrences removed, the gain of "Gain and work", does not predict the search's time (`tpr`: 46% fewer and 1.8× slower). The variables left for the search are the next candidate; `c prep` must count them first, the first simplification's eliminations included.

## Step 2b: the loop run to the end (27 Nov)

The user: "We should stop the simplification loop only if all possible procedures don't yield anything. Even a single eliminated clause or a variable might trigger a cascade ... progress is any change on the formula that is allowed under the rules, no counting literals or clauses, just a change in the formula." So no rule stops a procedure for a low yield or a work budget; a procedure that finds nothing must finish, to show it. The rounds end when a whole round changes nothing; a procedure runs again only when the formula changed since its own last run. The work focuses on `circuit-debugging` until it gives good results.

On `circuit-debugging` the loop now gives MaxCDCL's formula exactly (224,194 variables eliminated) and shows that MaxCDCL's rules allow nothing more there (no cascade; the complete shortening finds nothing). It takes 33.0 s against MaxCDCL's 24.7: of them about 4.7 s simplify, and about 27 s are checks that find nothing (subsumption about 18.5 s, shortening 7.8 s). The next work is to make those checks cheaper with the same results.
