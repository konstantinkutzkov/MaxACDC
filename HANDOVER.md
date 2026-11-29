# Handover: pruning constraints in a practical MaxSAT solver

Written on 15 November 2026 by the agent that worked with Konstantin Kutzkov on this project from 31 October to 15 November, for the agent that continues it. It states the objective, the current state, the next steps and the way we work. The details live in the files named below; this document is the map.

**Start here.** Read this file, then, in this order:
1. `solver/PLAN.md`, part 2: the section "Focus", the status table, and the tickets C17 and C18 (at the end of part 2).
2. `solver/notes/results.md`: the last three sections ("C17, step 1", "C18, step 2", "C18, step 5").
3. `solver/notes/c18_encodings.md`: the literature on encodings of counting constraints.
4. `solver/maxacdc/FORK.md`: what the fork changes in MaxCDCL, its switches, how to build and test it.
5. `solver/notes/practical_design_notes.md`, section 1: Lemma 2.4′ (the constraints with hard clauses) and its proofs.

Do not start any work before you have discussed it with the user (see "How we work").

---

## 1. The objective

**The project studies how pruning constraints are used in a practical MaxSAT solver: when they help, when they don't, and how they should be used in an optimal way** (the user, 13 Nov: "the paper is about studying the idea of adding constraints. When they help and when they don't, and how they should be used in an optimal way").

- **The theory paper was only the starting point.** The arXiv paper (public repository `konstantinkutzkov/max-2-sat-arxiv`, local folder `~/Desktop/max-2-sat`) introduced the pruning constraints (its Lemma 2.4) and proved exponential-time bounds for nontrivial classes of dense Max 2-SAT. The present work has very different objectives: general (unweighted, for now) MaxSAT instances of the kind found in the MaxSAT Evaluations, a modern CDCL-based solver, and empirical findings with practical relevance. The target venue is a journal like JAIR. The theory paper stays an arXiv announcement of the method.
- **The vehicle is MaxACDC**: a fork of MaxCDCL 2026 (the unweighted MaxCDCL of the evaluation) with the constraints added. Every result is reported as our solver against MaxCDCL. MaxACDC lives in the private repository `konstantinkutzkov/MaxACDC`, local clone `~/Desktop/Code/MaxACDC`.
- **The constraints.** For each variable v, a preferred literal ℓ_v is fixed once for all variables (the orientation, from the soft clauses: the sign of g_v = d2(v) − d2(¬v) + 2(d1(v) − d1(¬v))). The constraint C(ℓ_v) says: ℓ_v is true, or an escape holds, or the true terms weigh at most the bound b_v.
  - **Terms:** [D = 0] for each soft clause (ℓ_v ∨ D), and [E = 1] for each soft clause (¬ℓ_v ∨ E). For soft clauses of two literals these are single literals; equal terms are merged into weights, and complementary ones cancel.
  - **Bound:** b_v = d(¬ℓ_v) − d₁(ℓ_v) − 1, lowered by the cancellations.
  - **Escapes:** for each hard clause (¬ℓ_v ∨ R), the condition "R all false". This is exactly the case in which flipping v to ℓ_v would break that hard clause.
  - **Justification:** one-flip dominance. For a fixed orientation, one optimal assignment satisfies all constraints together (Lemma 3.1 of the design notes, extended to escapes). So the constraints are global facts that clause learning can use.
- **Two cases of one form.** A negative bound gives "ℓ_v unless a hard clause needs ¬ℓ_v". This is the dominating-unit condition on the soft clauses, close to known redundancy notions (CPR clauses, IJCAR 2022; blocked clauses). A bound of 0 or more gives a counting constraint. **The counting constraints are the contribution** (the user, 14 Nov: "the really interesting contribution is the counting constraints ... preference constraints are just a special case of counting constraints"). Every plan includes them from the start, with their power preserved as far as the cost allows.
- **The standing rules of the focus** (`solver/PLAN.md`, "Focus"):
  - by default every variable gets its constraint; leaving one out or dropping it is allowed only as an informed decision after analysis and deliberation with the user;
  - every result says where the constraints act (coverage);
  - where the constraints don't help, that is a finding, recorded with its mechanism.

## 2. Where things are

| What | Where |
|---|---|
| Plan, tickets, decisions with the user's words | `solver/PLAN.md` (part 2: MaxACDC, tickets C01–C22; part 1: the earlier prototype AccuSolver, retired in C21, tag `accusolver-last`) |
| Results, by ticket and date | `solver/notes/results.md` |
| Lemmas and proofs (Lemma 2.4′, Lemma 3.1, MaxCDCL's extended formula) | `solver/notes/practical_design_notes.md` |
| Literature on encodings (C18, step 1) | `solver/notes/c18_encodings.md` |
| The fork: changes, switches, build, exactness | `solver/maxacdc/FORK.md`; code in `solver/maxacdc/code` (`core/Solver.cc`, `core/Solver.h`, `simp/Main.cc`; our code is marked "MaxACDC") |
| The encoder (`-acdc-encode`) | `encInit()` and helpers in `core/Solver.cc` |
| The old check (`-acdc-fixed`), removed in C21 (17 Nov) | at the git tag `acdc-fixed-last` (`pcInit()`, `pcCheck()` and friends in `core/Solver.cc` there) |
| Datasets and how they were obtained | `data/README.md` (sections 6–8), `data/fetch.sh` (with checksums), `data/sets.csv` |
| MaxCDCL's runs, run once and kept | `solver/results/maxcdcl_baseline.csv`, tool `solver/tools/analysis/maxcdcl_baseline.py` |
| Exactness harness (brute force) | `solver/tools/fuzz.py`, configurations `solver/tools/fuzz_configs_maxacdc.txt` |
| Analysis tools of C17 and C18 | `solver/tools/analysis/c17_inventory.py`, `c18_sizes.py`, `c18_encode_test.py`, `c18_grid.py` |
| The paper's bibliography (master) | `~/Desktop/max-2-sat/paper/pruning_2_sat.bib` (119 entries, 25 of them related work added on 14 Nov, none cited yet) |
| The previous agent's memory (46 notes on rules, feedback, decisions) | `~/.claude/projects/-Users-konstantin-kutzkov-Desktop-Code-MaxACDC/memory/` (index `MEMORY.md`) |

**Environment (macOS).**
- **Python.** `python3` is 3.9. The harness needs 3.10 or later, so run it with `/opt/homebrew/bin/python3`. Run Python that reads downloaded instances with `python3 -I`.
- **Build.** `make -C solver/maxacdc/code/simp` gives `solver/maxacdc/code/simp/maxacdc`. Since C21 (16 Nov) every object writes its own dependency file, so a change to a header rebuilds every object that includes it; before, the Makefile did not, and the mismatched binary crashed at start.
- **Plain MaxCDCL** on current builds is the fork with `-no-acdc-low-degree` and no encoder flags. Before low-degree elimination became the default on 28 November, a bare invocation selected the plain baseline.
- **Downloads** go into their own new folder and are git-ignored. Ask the user before every download, giving the file name, source and size.
- **Git.**
  - Commits are made when a ticket closes, or with the user's approval, with explicit paths and the message `Cnn: <title>`.
  - MaxACDC is pushed "from time to time"; check first that the repository is private (`gh repo view konstantinkutzkov/MaxACDC --json isPrivate`).
  - Never push the old local branch `solver` of the paper repository.

## 3. The current state

### What was achieved

- **C17, step 1 (13 Nov): the gap and its size.**
  - Until then, the fork gave no constraint to a variable in any hard clause or in a soft clause of three or more literals (`pcSkipHard`). On a sample of 513 instances from ten MaxSAT Lib families with hard clauses (`data/README.md`, section 7), it built no constraint with a bound at all.
  - Under Lemma 2.4′, 94% of those variables get a constraint that can cut, nearly all of the negative-bound kind.
  - How the gap stayed unnoticed for six days is analysed in the ticket and in the memory note `constraint-gap-postmortem.md`.
- **Design decisions (13–14 Nov), all recorded in C17 and C18:**
  - the escape is needed and is exact for single flips; weaker variants cut optima (counterexamples in C17);
  - only whole constraints or whole clauses may be dropped, never parts of an escape;
  - the constraints go to the solver as clauses only, with the old check kept only as a reference;
  - counting constraints are planned from the start;
  - the representation should balance compactness against how much of the constraint's power it keeps.
- **C18, step 1 (14 Nov): literature** (`notes/c18_encodings.md`).
  - A constraint with a condition costs one guard clause on a counter's output, (ℓ_v ∨ escapes ∨ ¬o), and that keeps full propagation.
  - Merged terms must enter as weighted inputs.
  - There is no theory of how much propagation is worth.
  - Two gaps look open: sharing counters across overlapping neighbourhoods, and CNF encodings of one-flip dominance constraints of counting form.
- **C18, step 2 (14 Nov): static sizes** (`c18_sizes.py`, 1,083 instances).
  - On the C17 sample the counting part costs nothing; the cost is in escapes from long hard clauses.
  - Where counting constraints occur, exact encodings are affordable in clauses but heavy in auxiliary variables on dense instances (up to 174 times the formula's variables), and a sample with the same clause budget keeps only 4% to 40% of the prunings there.
  - **In the unweighted MaxSAT Lib, only crafted families (`maxcut`, `ramsey`, `kbtree`) have soft clauses longer than one literal.** So counting constraints arise only in crafted and random classes; on application instances every constraint is a single clause.
- **C18, steps 3 and 4 (14 Nov): the first version.**
  - `-acdc-encode` (a working name the user has not confirmed) writes, at the start, every constraint in its smallest exact form: a unit, one clause, the plain family, Sinz's sequential counter or the generalized totalizer. Escapes from long hard clauses get auxiliary literals, per pair or through prefix and suffix chains shared by the clause.
  - It passes a brute-force test of the encoder (`c18_encode_test.py`: the constraints equal those of `c17_inventory.py`, and the clauses allow exactly the assignments that the constraints allow) and the exactness harness.
- **C18, step 5 (15 Nov): the pilot at 60 s** (`c18_grid.py`, `results/c18_grid.csv`).
  - On the Max 2-SAT panel, our solver needs 0.66 of MaxCDCL's instructions, against 0.80 with the old check.
  - On 788 new instances it solves 554 against MaxCDCL's 568. The constraints cut the conflicts on seven of nine families where MaxCDCL needs at least a second, but each conflict costs 1.2 to 1.7 times as much.
  - Three removable causes slow it down: MaxCDCL's subsumption on our long clauses; the auxiliary variables as decision variables; and the size of exact forms with long terms or escapes.
  - **The user's verdict:** 60 s results are a pilot. More than 200 instances remain unknown, and instances solved in seconds are of little interest.

### Ticket status

- **C17** (every variable gets its constraint): open, highest priority. Steps 1 to 3 are done; step 4 (the measurement) has its pilot; step 5 is the review of every earlier ticket against instances with hard clauses.
- **C18** (the representation: constraints as clauses): open, high priority. Steps 1 to 5 are done; steps 6 to 9 are next.
- **Earlier tickets:** C01–C16 are all marked "to review after C17". C07 (weighted instances) is open. C08 and C15 are parked, which means frozen until the user decides otherwise.

### Not committed

Nothing has been committed since `71ff409` ("C08 parked: sums of constraints"). Uncommitted in MaxACDC:
- **Modified:** `data/README.md`, `data/fetch.sh`, `data/prepare.sh`, `solver/PLAN.md`, `solver/maxacdc/FORK.md`, `solver/maxacdc/code/core/Solver.cc`, `Solver.h`, `simp/Main.cc`, `solver/notes/results.md`, `solver/results/maxcdcl_baseline.csv`, `solver/tools/fuzz_configs_maxacdc.txt`.
- **New:** `solver/notes/c18_encodings.md`, `solver/results/c17_inventory.csv`, `c18_grid.csv`, `c18_sizes.csv`, and `solver/tools/analysis/c17_inventory.py`, `c18_encode_test.py`, `c18_grid.py`, `c18_sizes.py`.

In the paper repository, `paper/pruning_2_sat.bib` is modified by us; the PDF and the `arxiv_submission` files there are the user's own.

## 4. Next steps

In this order, each discussed with the user first:

1. **A pending question:** should MaxCDCL's one-hour runs on the 220 instances it does not solve in 60 s start now?
   - Breakdown: `maxcut` 169, `maxclique` 23, `ramsey` 14, `logic-synthesis` 10, `frb` 3, `drmx-cryptogen` 1.
   - They don't depend on our code, so they can use the machine while steps 6 and 7 are coded.
   - Cost: at most about 37 hours with 6 jobs. Their solved runs go into the store once.
2. **C18, step 6: auxiliary variables never decided.**
   - The proposal: non-decision variables with one-way definitions, and at each solution every unassigned one gets its defined value, which satisfies every clause. This needs a definition record per auxiliary variable.
   - Background: as non-decision variables without that completion, they stayed unassigned, and MaxCDCL's check of its solutions failed (it prints "c clause N non-satisfied" and aborts). That is why they are decision variables now.
   - The alternative: two-way definitions, as MaxCDCL has for its soft-clause variables p_c.
3. **C18, step 7: our clauses out of MaxCDCL's subsumption.**
   - The subsumption runs at the end of the initialization and at every simplification point of the search (`eliminate()`, `eliminateEqLits()` → `backwardSubsume()` → `subsumeClauses()`).
   - Only clauses of at most 7 literals subsume (`fSbsmLimit`), but each one is checked against every clause that contains its rarest variable, and our long clauses nearly always do.
4. **C18, step 8: a budget per constraint and in total.** Over budget, a counting constraint gets a score-biased sample of its clauses, or is dropped where a sample keeps little; a preference constraint is kept or dropped. The user proposed biasing by literal degree weighted by clause length, scored against the complement, and drawing at random rather than always picking the same literals.
5. **C18, step 9: preprocessing improvements.** Better void detection, counters shared across overlapping neighbourhoods, and the order of terms inside each counter.
6. **Our solver's long runs on the hard instances,** after steps 6 and 7. The measurement is agreed with the change.
7. **Then:** C17 step 5 (the review of earlier tickets), C07 (weighted instances), the thorough evaluation with long runs and several seeds, and the paper.

**Small open decisions:**
- the switch's name (`-acdc-encode` is a working name);
- the orientation: the fork's rule, or the "tie" variant of C17 step 1, which breaks ties by the fewest escapes and was better where most variables are in no soft clause;
- whether [D = 0] terms should use MaxCDCL's own literal ¬p_c, which would mean writing the encoding after MaxCDCL creates its soft-clause variables.

## 5. How we work

This section is also material for the AI-usage section of the paper.

**Roles.**
- **The user** is the researcher and the author, an expert in exact algorithms. They set the direction, make the decisions, contribute key ideas, and judge results.
- **The agent** analyses, proposes and criticizes, designs, implements, tests, runs the experiments the user has agreed to, reports, and keeps the plan and the notes in order.

**The loop: discuss, then gather evidence, then code.**
- **An idea is discussed first, one point at a time.** The agent gives its opinion and criticizes ideas, including the user's, with counterexamples where an idea is unsound. An example from 13 Nov: the user asked whether constraints could ignore the hard clauses, and the answer was a two-clause counterexample in which they cut every optimum.
- **What is agreed goes into a ticket in `solver/PLAN.md` before anything is run or coded,** with the user's words quoted.
- **Every experiment's design is agreed before it runs:** the instances, the time limit, the measures and the machine time. The measurement is agreed together with the change it measures. 60 s runs are pilots; results for the paper need hard instances and runs of hours.
- **Every change passes the exactness gate** (the brute-force harness, and tests of the new code) before it is measured.
- **Reports open with their conclusion.**
  - The headline is our solver against MaxCDCL, on average over a stated panel (never "ours against ours"; say "our solver with or without X").
  - Report the coverage, and say what a result does not show.
  - When a result surprises, find the mechanism from the code or a profile before proposing any change.
- **The user decides on downloads, commits, and the names they will see.** The agent asks first.

**Who contributed what** (summarized from the tickets, which quote the user):
- **The user:**
  - found the decisive design gap (variables in hard clauses had no constraint) during an unrelated discussion, insisted that it become the top-priority ticket, and refined the rule to "by default, every variable gets its constraint; dropping only by informed decision";
  - decided to represent the constraints by clauses only and to study how to sample them;
  - proposed auxiliary variables for the conjunctions in escapes, and greedy hitting-set algorithms over the escape sets to get shorter clauses;
  - proposed sharing prefixes of the clauses, which led to the counter encodings;
  - asked for a balance between compactness and strength rather than full power;
  - identified the counting constraints as the contribution;
  - proposed biased and randomized sampling;
  - insisted on hard instances.
- **The agent:**
  - quantified the gap and its history;
  - analysed the escapes: why they are needed, a counterexample to each proposed relaxation, and their exactness for single flips;
  - made the hitting-set idea exact: the clauses of a negative-bound constraint are exactly the minimal hitting sets of its escape sets, and a smaller hitting set gives a stronger clause;
  - connected the prefix idea to the existing literature on counter encodings;
  - searched the literature (CPR clauses, dominance breaking, cardinality and conditional cardinality encodings) and added the references to the bib;
  - implemented the encoder and the analysis tools, and wrote the brute-force tests;
  - ran the agreed experiments and traced the slowdowns to their causes with a profile.
- **Corrections from the user that shaped the process:**
  - discuss before coding;
  - a skip rule needs a counter, and "sound" must never stand in for "useful";
  - run MaxCDCL once per instance and seed, and never rerun it;
  - show where a reference wins before trying to keep its gain more cheaply;
  - easy instances are of little interest.

**The theory paper's AI-use statement** sits just before its references. It credits the author with the approach, Lemma 2.4 and Corollary 3.5, and lists no AI co-authors (an arXiv rule). The practical paper will need its own statement; the paragraphs above are its raw material.

## 6. What else I'd pass on

- **Sound is not useful.** The gap of C17 survived six days because soundness had a hard gate and usefulness had none. Give every rule that skips or drops something a counter by reason from its first version, and report coverage on the instance classes the paper targets, not only on the panel at hand.
- **The theory's panel can mislead.** On Max 2-SAT without hard clauses every rule looked harmless; on typical evaluation instances most variables are in hard clauses and in no soft clause.
- **Application instances have unit soft clauses.** There the constraints are single clauses near known dominance and CPR clauses. The counting constraints, which are ours, need crafted or random classes with non-unit soft clauses (Max-Cut, Max 2-SAT, Ramsey, `kbtree`). That shapes both the evaluation and the paper's claims.
- **MaxCDCL internals that matter:**
  - it checks every clause on its solutions, so auxiliary variables must end up assigned;
  - its subsumption runs during the search too;
  - its preprocessing eliminates variables that occur in no soft clause before the constraints are built (they are "gone": up to 63% of the variables on `drmx-atmostk`);
  - its lookahead propagates all hard clauses, ours included.
- **Measuring.** Instructions (`/usr/bin/time -l`) are deterministic for a given seed and are the main measure; conflicts and the instructions per conflict explain them. Seeds matter: conflicts vary by a factor of 1.5 to 4 between seeds on the same instance. Keep the best cost and progress of every run that times out. Separate start-up costs from search costs, for example by splitting instances at one second of MaxCDCL's CPU time.
- **Practical traps:**
  - `zsh` does not split words in unquoted variables, so use arrays;
  - give a harness configuration that starts with a dash as `--config=-acdc-encode`;
  - a run killed by SIGKILL loses its output: the fork prints its statistics on SIGTERM and at its own `-cpu-lim`.

## 7. Commands

Run in `solver/` unless noted.

```bash
make -C maxacdc/code/simp clean && make -C maxacdc/code/simp
```

```bash
/opt/homebrew/bin/python3 tools/fuzz.py --solver maxacdc/code/simp/maxacdc --configs tools/fuzz_configs_maxacdc.txt --unweighted --exit-codes 20,30 --save-dir tests/regressions_maxacdc --count 1000
```

```bash
/opt/homebrew/bin/python3 tools/fuzz.py --solver maxacdc/code/simp/maxacdc --config=-acdc-encode --unweighted --max2sat --exit-codes 20,30 --save-dir tests/regressions_maxacdc --count 1000
```

```bash
python3 -I tools/analysis/c18_encode_test.py --count 300 --seed 1
```

```bash
python3 -I tools/analysis/c18_encode_test.py --count 150 --seed 1 --long
```

```bash
python3 -I tools/analysis/c17_inventory.py report
```

```bash
python3 -I tools/analysis/c18_sizes.py report
```

```bash
/opt/homebrew/bin/python3 tools/analysis/c18_grid.py report
```

```bash
python3 tools/analysis/maxcdcl_baseline.py show
```

The grid takes a copy of the binary (`--binary`), so that a rebuild during a long run does not change it; every row records the binary's hash.
