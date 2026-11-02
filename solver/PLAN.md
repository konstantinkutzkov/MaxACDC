# Solver work plan

This file tracks the engineering work on the exact Max-SAT solver with pruning constraints. The design discussion is in `notes/practical_design_notes.md` and `notes/practical_handoff.md`.

## Decisions

- **Focus.** The pruning constraints, and evidence that they are useful. Component decomposition, caching and clause learning are secondary, and they stay off in the first experiments so that the constraints are the only difference between runs.
- **Language.**
  - The solver is C++20, built with CMake.
  - Tooling is Python: generators, brute force, the experiment runner and analysis.
- **Search.** Iterative, with an explicit trail and decision levels, so that backjumping or learning can be added later.
- **Scope.**
  - General weighted partial Max-SAT in WCNF, with clauses of any length and hard clauses.
  - Max-Cut is read as weighted Max 2-SAT, using the encoding in `data/README.md`.
- **Baselines.**
  - Our own solver with the constraints switched off (the ablation).
  - MaxCDCL (`github.com/zjl9959/enMaxCDCL_CP26`, MIT) and the MaxSAT Evaluation 2024 exact solvers.
  - Porting the constraints into MaxCDCL comes later, and only if they prove useful.

## Conventions

- **Names.**
  - The score is the satisfied soft weight.
  - UB means "at most UB is satisfiable below this node". LB is the score of the incumbent. A node is pruned when UB ≤ LB.
  - The MaxSAT Evaluation "cost" is the falsified soft weight. It appears only in the output.
- **Switches.** Every feature has a command-line switch. The defaults give the plain baseline.
- **Exactness gate.** A ticket closes only when the harness of T04 passes for every switch combination the ticket touches.
- **Benchmarks.** Run only Release builds, and check the build type first.
- **Downloads.** Ask before each download, giving the file name, source and size. Data goes into the ignored subfolders of `data/`.
- **Git.**
  - All work stays on the local branch `solver`. Never push.
  - When a ticket closes, update its status here and commit locally with the message `Tnn: <title>`.

## Status

Status: open, in progress, or closed. "Discuss" means the design is not settled yet, so we talk before coding.

| ID | Title | Status | Depends on | Discuss |
|---|---|---|---|---|
| T01 | Build skeleton | closed | – | |
| T02 | Instance reader and solution output | closed | T01 | |
| T03 | Python generators, brute force and checker | closed | – | |
| T04 | Exactness harness | closed | T02, T03 | |
| T05 | Core state: clauses, counters, trail | closed | T02 | |
| T06 | Iterative branch and bound with the trivial UB | closed | T05 | |
| T07 | Initial incumbent by local search | closed | T06 | |
| T08 | UB from disjoint inconsistent subsets | open | T06 | yes |
| T09 | Branching heuristics | open | T06 | yes |
| T10 | Statistics and machine-readable output | open | T06 | |
| T11 | Constraint store with counters | open | T05 | |
| T12 | C(v) on the nonpreferred branch | open | T11, T09 | yes |
| T13 | Constraint propagation | open | T12 | |
| T14 | Running sum check | open | T12 | |
| T15 | Partial constraints and orientation modes | open | T13 | yes |
| T16 | Experiment runner | open | T10 | |
| T17 | Benchmark sets | open | T03 | yes |
| T18 | Ablation study 1 | open | T14, T16, T17 | |
| T19 | Strength of C(v) on application instances | open | T03 | yes |
| T20 | External baselines | open | T16, T17 | |

## Milestone 0: foundations

**T01 Build skeleton.**
- Create the CMake project in `solver/` with this layout:
  - `src/`: the solver;
  - `tests/`: C++ unit tests;
  - `tools/`: Python;
  - `results/`: small CSV summaries.
- The Release build uses `-O3 -DNDEBUG`. The Debug build adds AddressSanitizer, UndefinedBehaviorSanitizer and invariant checks.
- Git ignores the build folders.
- Done when both builds compile cleanly on this Mac, and `msolver --version` and `msolver --help` work.

**T02 Instance reader and solution output.**
- Read:
  - WCNF in both formats: the 2022+ format with `h` lines, and the old `p wcnf n m top` header;
  - plain CNF, where every clause is soft with weight 1;
  - Max-Cut edge lists, via the encoding in `data/README.md`.
- Normalize clauses: drop tautologies, merge repeated literals, and turn empty soft clauses into a constant.
- Print the result in the MaxSAT Evaluation format (`o`, `s` and `v` lines), plus our score.
- Done when the unit tests on hand-written files pass, including weights, hard clauses and both WCNF formats.

**T03 Python generators, brute force and checker.**
- `tools/gen.py` generates:
  - random weighted partial Max-k-SAT with mixed lengths;
  - the paper's classes (reuse `make_instance` from `scripts/verify_dense_max2sat_random_models.py`);
  - Max-Cut on random, regular and block-model graphs.
- `tools/brute.py` computes the exact optimum by enumeration, up to n ≈ 22.
- `tools/check.py` verifies a claimed assignment and its score.
- Done when generation is deterministic for a given seed and brute force matches hand-computed cases.

**T04 Exactness harness.**
- `tools/fuzz.py` runs `msolver` on many small random instances under a list of switch configurations. Each instance has n ≤ 20, clause lengths 1–4, weights and hard clauses.
- For each run it compares the optimum with brute force and verifies the returned assignment.
- It shrinks each failing instance and saves it to `tests/regressions/`.
- Done when the harness runs end to end. From then on it gates every ticket.

## Milestone 1: baseline branch and bound

**T05 Core state.**
- Store literals, clauses and occurrence lists in flat arrays.
- Each clause keeps counters of its true and false literals.
- Keep the score bookkeeping: satisfied, falsified and open soft weight.
- The trail carries decision levels. Assign and undo cost O(occurrences).
- Done when a randomized assign/undo test restores the exact initial state, and the Debug invariants hold.

**T06 Iterative branch and bound with the trivial UB.**
- Run the search from an explicit decision stack, with chronological backtracking.
- Hard clauses are unit-propagated through the clause counters. A falsified hard clause prunes the node.
- The trivial UB is satisfied plus open soft weight. Prune when UB ≤ LB.
- At a leaf, update the incumbent.
- Done when T04 passes and the node counts are printed.

**T07 Initial incumbent by local search.**
- Before branching, run one-flip local search with restarts. Its score becomes the first LB. Switch `--ls`.
- Done when T04 passes and the gap between this LB and the optimum is logged.

**T08 UB from disjoint inconsistent subsets (discuss first).**
- At each node, find disjoint inconsistent subsets of soft clauses by unit propagation, as MaxSatz does. Each subset lowers the UB by its smallest clause weight.
- Before coding, decide on the variant (plain unit propagation or failed literals) and on cost limits. Read the MaxCDCL bound and the CP 2026 bound paper first.
- Done when T04 passes, with nodes and time compared with T06 on random Max 2-SAT.

**T09 Branching heuristics (discuss first).**
- Variable choice: weighted occurrences, a MaxSatz-style score, or Jeroslow–Wang.
- Value choice: the Jeroslow–Wang preference, which takes the literal with the larger J.
- Every choice gets a switch.
- Done when T04 passes for each switch.

**T10 Statistics and machine-readable output.**
- Count nodes, prunes by reason (UB, constraint conflict, sum check), forced literals, time and maximum depth.
- Track the progress metric: each closed subtree with k open variables adds 2^k.
- Print one JSON line per run, with the git commit and the build type.
- Done when the runner of T16 parses the output.

## Milestone 2: pruning constraints

**T11 Constraint store with counters.**
- A constraint has the form Σ wᵢ·termᵢ ≤ s. Each term is a literal, [D false] or [E true].
- Each constraint keeps counters: its slack and its open weight.
- Constraints sit on a stack tied to decision levels, so backtracking removes them.
- Clauses and constraints are linked through arrays. No watched literals, no hash maps.
- Done when, after random assign/undo sequences, the counters equal a recomputation from scratch.

**T12 C(v) on the nonpreferred branch (discuss first).**
- Generate C(v) from the residual formula at the node, in the weighted form for any clause length (design notes, Section 1).
- The preferred value comes from Jeroslow–Wang. The constraint is strict, so ties go to the preferred branch. Switch `--prune`.
- Before coding, settle the weighted k-CNF details.
- Done when T04 passes with weights and hard clauses, with node counts compared with Milestone 1 on random Max 2-SAT.

**T13 Constraint propagation.**
- Slack below 0 is a conflict.
- At slack 0, force the open terms false. A literal term becomes a forced literal, a D-term becomes a hard clause, and the literals of an E-term are forced false.
- Exclude any value that would trigger more weight than the slack allows.
- Deactivate a constraint once its slack reaches its open weight.
- Done when T04 passes and the statistics count forced literals and constraint conflicts.

**T14 Running sum check.**
- Keep the total slack S and P = Σₓ min(weight of open terms x, weight of open terms ¬x), both in O(1) per event. Prune when S − P < 0. Switch.
- Done when T04 passes and a unit test refutes x+y+z ≤ 1 together with ¬x+¬y+¬z ≤ 1 at the root.

**T15 Partial constraints and orientation modes (discuss first).**
- Dropping terms: drop long D-terms, and keep only a subset of the literals of each E-term. Both have parameters.
- Orientation modes: the preferred value chosen per node (the default), or a fixed global orientation π, which later learning will need.
- Every option gets a switch.
- Done when T04 passes for all combinations.

## Milestone 3: evidence

**T16 Experiment runner.**
- `tools/run.py` runs configurations × instance sets × seeds, with timeouts.
- It collects the JSON lines into CSV files in `results/`, recording the commit, the build type and the machine.
- Done when a small grid runs end to end.

**T17 Benchmark sets (discuss first; ask before downloading).**
- Downloads: step 1 of the order in `data/README.md`: Biq Mac (9.6 MB), Gset (10.6 MB), Borchers–Furman, and the MaxSAT Lib family `maxcut` (0.8 MB).
- Generated families with fixed seeds:
  - random Max 2-SAT at several densities;
  - the paper's classes;
  - Max-Cut on regular graphs and block models.
- Keep a list with checksums and known optima.
- Done when the sets are in place and the known optima are confirmed on the small instances.

**T18 Ablation study 1.**
- Compare four configurations with the same branching:
  - the baseline of Milestone 1;
  - with C(v);
  - with propagation added;
  - with the sum check added.
- Measure nodes and time on the T17 sets.
- Done when there is a results table and a short note in `notes/results.md`.

**T19 Strength of C(v) on application instances (discuss first; ask before downloading).**
- Use the MaxSAT metadata (52 MB) to pick families, then download only those.
- Measure slack against open weight at the root and after random partial assignments.
- This tests the hypothesis that hard or heavy clauses weaken C(v).
- Done when there is a note with the statistics.

**T20 External baselines (ask before downloading).**
- Build enMaxCDCL and the 2024 exact solvers (MaxCDCL2024, EvalMaxSAT, and possibly others) on macOS.
- Run them on the T17 sets on the same machine.
- Done when there is a comparison table.

## Backlog (not ticketed yet; discuss first)

- Branching by constraint strength: choose the variable whose C(v) would be strongest.
- Branching inside a constraint: enumerate the allowed patterns when the open terms clearly outnumber the slack.
- Clause learning in the style of MaxCDCL (soft conflicts), with a global orientation so that it stays sound.
- Detecting independent components, a secondary feature.
- Porting the constraints into MaxCDCL.
- Proof logging, using the dominance rule of Bogaerts et al.
