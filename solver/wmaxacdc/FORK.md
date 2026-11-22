# WMaxACDC: the fork of WMaxCDCL 2026

WMaxACDC adds MaxACDC's constraints, with weights, to WMaxCDCL 2026, and the switching mode of C39; the plan is C41 in `../PLAN.md`. This folder starts as an unchanged copy of WMaxCDCL 2026. `README.md` and `code/LICENSE` are the originals: MIT, © 2023 Jordi Coll, Shuolin Li and Chu Min Li.

## Origin

`solver-WMaxCDCL2026.zip` of the MaxSAT Evaluation 2026, Zenodo record [21358014](https://doi.org/10.5281/zenodo.21358014), downloaded on 2026-11-05. Its checksum is in `../external/README.md`, and the archive itself is in `../external/wmaxcdcl-2026/`.

- Copied on 2026-11-21, from the archive: `README.md`, `.clang-format`, `.gitignore`, and `code/` without `code/deps/` (53 files). The sources are those of `../external/wmaxcdcl-2026/src/WMaxCDCL2026/`, from which `bin/wmaxcdcl` was built on 5 Nov (frozen as `../results/raw/c07_screen/wmaxcdcl`, checksum `16ed8138176d`, the binary of C07's runs).
- Left out, and still in `../external/wmaxcdcl-2026/`:
  - `bin/`: Linux binaries, the evaluation's run scripts, and the macOS builds of 5 Nov;
  - `code/deps/`: the SCIP 9.2.4 tarball;
  - `debug/`: test instances;
  - `doc/`: the solver description;
  - `tools/`: build scripts that expect the original layout;
  - `.vscode/`.

## Changes against WMaxCDCL 2026

Each change is marked "WMaxACDC" in the code.

- `code/simp/Makefile`: the binary is `wmaxacdc` instead of `wmaxcdcl`.
- File permissions: the archive marks every file as executable; here they are 644.
- `code/mtl/template.mk`: every object writes its own dependency file while it compiles (`-MMD -MP`), as in MaxACDC (C21). WMaxCDCL's `depend.mk` covered the objects of `code/simp/` only, so a change to `core/Solver.h` left the core objects stale.
- **A read past the end of a clause** (WMaxCDCL's defect; `core/SolverTypes.h`, `Clause::shrink`).
  - `ClauseAllocator::alloc` gives a learnt clause two extra words and any other clause one while `extra_clause_field` is on, which SimpSolver's elimination at the start sets; `free` counts them the same way. `shrink` copied two extra words for every clause with extras, so for an original clause it read the word after the clause. When the clause was the last in the clause store, that word lay past the store's end.
  - AddressSanitizer found it on one formula of 500 of the weighted default draw (heap-buffer-overflow in `shrink`, from `strengthenClause` in `backwardSubsumptionCheck`, in the elimination at the start). The garbage landed in a word no one reads, so answers were not affected.
  - The fix copies the second word for learnt clauses only.
  - MaxACDC has the same code (`maxacdc/code/core/SolverTypes.h`, and its SimpSolver sets `extra_clause_field` too); C22's sanitizer sweep of the unweighted draws did not meet it.
- **An integer overflow in a statistic** (WMaxCDCL's defect; `core/Solver.h`, `core/lookahead.cc`).
  - After each lookahead call that closes its node, WMaxCDCL adds the bound `lb` to `totalPrunedLB` and `lb * lb` to `totalPrunedLB2`, both `int64_t` (its comment: "TODO: check overflow?"). The square overflows once the bound passes about 3.04 × 10⁹, which weights of 10⁹ reach.
  - UndefinedBehaviorSanitizer found it on the weighted Max 2-SAT draw, seed 1, for example on formulas 95 and 479 (signed integer overflow in `lookahead.cc`).
  - Both sums feed only the printed mean and deviation of the pruned bounds (`printSearchStatistics`), never the search. They are now `double`.
- **`o` and `c LB` lines are flushed when printed** (`core/logs.cc`), as in MaxACDC. Through a pipe, standard output is fully buffered, so the recorded times of the `o` lines were wrong, and a run that ended with `_exit()` lost the end of its output. At `-cpu-lim=5` on `ising2.5-150_5555`, through a pipe, WMaxCDCL's report ends without its second `c *** INTERRUPTED ***` line. With the flush, our runner no longer needs a pseudo-terminal for this solver.
- **The stop at a safe point,** as in MaxACDC (C21).
  - WMaxCDCL printed its report inside the signal handler, where `printf` and the statistics are not safe, and then called `_exit()` without a flush.
  - Now the first SIGINT, SIGXCPU or SIGTERM sets `Solver::stopRequested` (`core/Solver.h`) and starts a 10-second alarm. `search()` checks the flag at the top of its loop and calls `onStop` (`interruptedExit` in `simp/Main.cc`), which prints the same report as before, flushes it, and exits with 1.
  - The alarm, or a repeated SIGINT or SIGTERM, ends a run outside the search at once, with `c *** INTERRUPTED *** (outside the search; no statistics)` written by `write()`. A repeated SIGXCPU is ignored.
  - Between the solvers of the lexicographic stages (`checkOrCreateBLOInstance`), the handler has no solver to ask (`kBaseSolver` is null), and the run ends at once.
- **SIGABRT keeps its default action** (`simp/Main.cc`). WMaxCDCL sent it to the report of an interrupt, so a failed assertion (the default build checks the final model) printed `c *** INTERRUPTED ***` and exited with 1, which a runner reads as a timeout. Now the run ends as a crash.
- `code/utils/Options.h`: the loop that pads `--help` counts with a signed integer, as in MaxACDC (C21). With the unsigned `32 - strlen(name) * 2`, an option name of 17 characters or more would print spaces forever. WMaxCDCL's own names are shorter; ours will not be.

### The encoder with weights (C41, step 2, 21 Nov)

The switch `-acdc-encode` gives every variable its constraint of Lemma 2.4′ with weights and writes it at the start as clauses, as MaxACDC does for unweighted formulas. The code is `core/AcdcEncode.cc`: MaxACDC's encoder (`maxacdc/code/core/AcdcEncode.cc`, C17 to C33), changed for weights as `tools/acdcw.py` is (C07, step 2; `notes/c07_design.md`, sections 2 and 5).

- **Where.** In `addHardClausesForSoftClauses` (`core/Solver.cc`), right after `nbOriginalVars = nVars()`, before the soft literals exist, as MaxACDC's hook in MaxCDCL. There `softClauses[i]` holds the soft clauses and `weightsBckp[i]` their weights. The auxiliary variables are numbered after `nbOriginalVars`, so the `v` line leaves them out. Not in the solvers of the lexicographic hardening stages (`isBMOHardenMode`).
- **The constraints,** as MaxACDC's, with weight sums: the orientation of each variable (the soft units' weight counted twice, plus the binary soft clauses'), the bound W(¬ℓ) − W1(ℓ) − 1 (the non-strict one, with `-acdc-nonstrict`, one higher), one-literal terms merged and complementary ones cancelled, and a term of a soft clause of three or more literals with that clause's weight. The rounds, the escapes refuted by unit propagation, the fixed kind and the two void kinds are MaxACDC's. Weights, bounds and sums are 64-bit; the orientation is computed in 128 bits.
- **The delay** of a counting constraint is the fewest terms whose weight exceeds the bound, plus the escapes. `-acdc-delay-maxacdc` uses MaxACDC's formula, ⌊bound / gcd⌋ + 1 plus the escapes: the same for equal weights, but not when merged terms weigh 1 and 2.
- **The forms** (`encPlan`, used by both the selection's estimate and the writer, so the budget counts what is written):
  - MaxACDC's choice among the plain family, Sinz's sequential counter (equal weights only) and the generalized totalizer, the smallest. It applies when MaxACDC's own count does (a table of b + 1 counters: every unweighted formula), when the weights are equal after their gcd, or when the constraint has at most `-acdc-max-terms` (12) terms.
  - There, with a large bound, the plain family's count enumerates the minimal sets, up to MaxACDC's cap of 1,000,000. The totalizer has a cap of its own, 1,000,000 clauses plus variables; MaxACDC's has none.
  - A wider constraint with large unequal weights keeps its 12 heaviest terms with the same bound, fewer while it has more than `-acdc-max-sets` (100,000) minimal sets, and takes the plain family: weaker, still exact (`acdcw.py`'s `plan_form`).
- **The rest is MaxACDC's:** the escapes as pairs or chains, a term variable per constraint, the selection's estimate and its order (the delay, then the mean degree of all the constraint's literals in short hard clauses, then the size). So with hard clauses and a budget that binds, the kept constraints can differ from `acdcw.py`'s, whose estimate counts the plain form and whose degree counts the one-literal terms only.
- **A conflict of the units at level 0** (the rounds' fixed literals, the encodings' unit clauses) means that the hard clauses have no model: the units hold in an optimal solution whenever there is one (Lemma 3.1). Then `ok` is false and `initialization()` (`core/InitAndRecover.cc`) stops, and the run reports the formula unsatisfiable. MaxACDC asserts that no conflict occurs.
- **Until step 3** the auxiliary variables were ordinary decision variables, with the value of their role first (as MaxACDC before C18, step 6: exact, but the search may branch on them).

### MaxACDC's hooks into the search (C41, step 3, 21 Nov)

MaxACDC's C18, steps 6 to 7c, in WMaxCDCL's code. Each is active only with `-acdc-encode`.

- **Written out where WMaxCDCL's elimination would remove them** (`encInline`, `core/AcdcEncode.cc`; MaxACDC's C18, step 7b). Before the auxiliary variables exist, encInit's buffer goes through WMaxCDCL's elimination by resolution, without its propagation and its budget. A variable that qualifies is replaced by its resolvents. The rules are WMaxCDCL's (`eliminate`, `buildElimHeap`, `eliminateVar` in `core/eliminateVars.cc`), which differ from MaxCDCL's in three points:
  - a candidate needs only an occurrence (MaxCDCL also wanted fewer than 50 in one sign);
  - no resolvent may pass 20 literals (`clause_limit`; MaxCDCL allowed 200 when one side has a single clause);
  - only the first round (grow −2) runs when the formula has more than 20 clauses per variable, counted as WMaxCDCL counts them: each soft clause of k ≥ 2 literals adds k + 1 clauses and a soft literal (`createHardClausesFromLits`).
  - The rounds (grow −2, 0, 2) and their bounds are the same; the order is the order made.
- **Not decision variables, decided last** (`encCompNext`; MaxACDC's C18, step 6). `encFlush` makes the kept auxiliary variables solver variables with `newVar(!role, false)`. When the order heap is empty, after the soft literals, `pickBranchLit` (`core/Solver.cc`) decides the open ones, each with the value of its role. `cancelUntil` and `cancelUntilBeginning` reset the cursor. In this last phase every soft literal is assigned, so `search()` skips the lookahead. Counters: `comp_decisions`, `comp_conflicts` (conflicts at the levels of the phase), `comp_missed`.
- **Not candidates of the elimination** (`buildElimHeap`; MaxACDC's C18, steps 7a and 7c), except a pure one, which goes with no resolvent. Counter `elim_skipped`, the candidate slots skipped over all calls.
- **Our long clauses out of the subsumption** (MaxACDC's C18, step 7). Every clause that `encAddClause` writes carries the flag `Clause::acdc()` (`core/SolverTypes.h`; `lbd` gave up one of its 23 bits). The flag is kept by `ClauseAllocator::reloc`, and, through `savedClauseAcdc`, by the rebuild of the original clauses after a failed upper bound (`saveClausesAndSoftLits` and the restore in `core/InitAndRecover.cc`). In the two subsumption loops (`subsumeClauses` in `core/subsumption.cc`, `simplesubsumeClauses` in `core/eliminateVars.cc`), a clause of ours longer than 7 literals is not a candidate: it is neither removed nor strengthened. MaxCDCL's limit `fSbsmLimit` was 7; WMaxCDCL has none, so the constant is MaxACDC's value. Counter `sbsm_skipped`.
- The `v` line already leaves the auxiliary variables out, since they come after `nbOriginalVars`.
- **The switches** (`simp/Main.cc`, category WMAXACDC): `-acdc-encode`, `-acdc-encode-dump`, `-acdc-budget`, `-acdc-max-delay`, `-acdc-order-delay`, `-acdc-order-degree`, `-acdc-gate-hard-only`, `-acdc-nonstrict` and `-acdc-nonstrict-budget` as MaxACDC's, and `-acdc-delay-maxacdc`, `-acdc-max-terms` and `-acdc-max-sets`. A switch that would have no effect stops the run, as in MaxACDC (C21). The line `c acdc-encode {...}` comes at the end of the run, and at an interrupt.
- **The dump** (`-acdc-encode-dump`) is MaxACDC's, with the weight first on each `c acdc-enc soft` line, and a line `c acdc-enc kept var|ns <variable> <one|plain|seq|gte> <terms kept> <terms>` for every constraint written. `tools/analysis/c41_encoder_check.py` reads it.

- **The orientation counts every soft clause** (C43, 21 Nov; as MaxACDC's C43): w2 is the weight of a literal's soft clauses of two or more literals, not only of its binary ones, so the orientation picks the literal with the smaller bound W(-l) - W1(l) - 1 over all soft clauses. `-acdc-orient-short` keeps the old rule (`orient_short` in the `c acdc-encode` line); `tools/acdcw.py` follows (`--orient-short`).

- **The pair search without the list scans** (C44, 22 Nov; WMaxCDCL's own code, which MaxACDC does not have): before the search, `findAMOs` sets each soft literal false in turn, and every soft literal that unit propagation then sets true makes a pair. `addConflictLit` stored a pair after a scan of both lists; with `-acdc-encode`, one mark per pass replaces the two scans. Every addition puts each literal in the other's list, so the lists come out the same and in the same order, and the search does not change. Without `-acdc-encode` the code is WMaxCDCL's. On the dense networks of mpe, the constraints give a soft literal thousands of partners, and the scans took up to 208 s (`notes/results.md`, C43's dense batch).
- **The long terms as indices** (C46, 22 Nov; `core/AcdcEncode.cc`; the user: "we should strive for a memory efficient solver"): each long term of a constraint is the pair (weight, index of its soft clause in encInit's `S`), not a copy of the clause without one literal; the writer, encSelect's estimate and its degree key read the literals from `S` in its order and skip that literal, so they see the same literals in the same order. The constraint lists are moved, not copied, and the degree key returns 0 at once when no hard clause has 2 or 3 literals (every degree is 0). The same clauses in the same order (`tools/analysis/c46_check.py`); the copies cost MaxACDC's encoder 4.2 to 5.0 GiB on set covering (the C44 audit).
- **The pair lists as arrays or bitmaps** (C46, step 2, 22 Nov; `core/Solver.cc`, `findAMOs`, `partitionAMOSets`; the user: "OK, implement the hybrid with lists sorted by id and let's see if the memory usage drops enough"). With `-acdc-encode`, each soft literal keeps its partners as positions in `allSoftLits`: a plain array while it takes no more bytes than a bitmap over all positions, the bitmap from then on (`amoSets`, `amoAdd`). The probing is unchanged: the same order, the same failed literals, the same `c mutexes` line. After the probes the arrays are sorted, a line `c amo sets` gives their sizes, and `partitionAMOSets` runs WMaxCDCL's greedy with each seed's partners entering its sort in the order of their positions instead of the order in which the probes found them; the groups can differ only through ties of that sort, and they enter the search only through `addPBConstraints`. The independent-set step's lists are freed before the probes (`clear(true)`). Without `-acdc-encode`, `findAMOs` and `partitionAMO` are WMaxCDCL's. With our clauses the lists held up to 90 million entries on mpe's dense networks (1.2 GiB against WMaxCDCL's 0.26 GiB; `tools/analysis/c46_pairs_check.py`).
- **Sparse pair sets as gaps** (C46, step 3, 22 Nov; `core/Solver.cc`, `amoAppend`, `amoMergeProbe`, `amoForEach`; the user, on the Ising chains left at about 1.9 times WMaxCDCL's memory: "OK, then implement it"). A set that is not a bitmap is now the gaps between its sorted positions (x - previous - 1, 7 bits per byte, LEB128) in two streams: `block`, written at the literal's own probe by merging its new partners into what earlier probes added, and `tail`, the positions added since, which arrive in increasing order because the probes run in the order of the positions. Reading merges the two streams, so every set is read in increasing order as in step 2, and the groups and the search are those of step 2. The bitmap replaces the gaps once the set holds more than 2 amoWords positions, about 1/32 of them, as step 2's arrays did (step 2c: with the gaps alone a dense set waited until about 1/8, and the peak on mpe's densest network rose from 94 to 109 MiB; now 72), or once the gaps take more bytes than the bitmap.

**Not ported, since WMaxCDCL does not have the defect:**
- MaxACDC's two fixes of C22. WMaxCDCL already pushes `curr_activity` before it inserts a new variable into `elim_heap` (`newVar`, `newAuxiVar`). Its `propagate()` never allocates a clause (MaxCDCL's called Sinz's reasoning, which did), so the clause reference that `subsumeClauses` keeps across `simpleStrengthenClause` cannot move.
- C33's fix of the hardening at an upper bound of 1: WMaxCDCL hardens by weight.

## Build

On macOS, without SCIP: `make -C code/simp` gives `code/simp/wmaxacdc`. The build embeds the build date and the git commit, so two builds of the same source differ in their checksums. Without options, this binary is the configuration WMaxCDCL2026 of the evaluation. It reads weighted and unweighted instances.

A build with the sanitizers, as for MaxACDC (`make d` gives `wmaxacdc_debug`; run it with `ASAN_OPTIONS=detect_leaks=0`, and `UBSAN_OPTIONS=halt_on_error=1` so that undefined behaviour fails the run):

```bash
CFLAGS="-Wall -Wno-parentheses -std=c++14 -fsanitize=address,undefined -fno-omit-frame-pointer" LFLAGS="-Wall -fsanitize=address,undefined" make -C <a copy of code>/simp d
```

## Exactness

Every change must pass the gate against brute force, run in `solver/`, on both draws of weighted formulas, seeds 1 and 2:

```bash
python3 tools/fuzz.py --solver wmaxacdc/code/simp/wmaxacdc --configs tools/fuzz_configs_wmaxacdc.txt --exit-codes 20,30 --save-dir tests/regressions_wmaxacdc --count 1000 --seed 1
```

```bash
python3 tools/fuzz.py --solver wmaxacdc/code/simp/wmaxacdc --configs tools/fuzz_configs_wmaxacdc.txt --exit-codes 20,30 --save-dir tests/regressions_wmaxacdc --count 1000 --seed 1 --max2sat
```

The default draw is weighted partial Max-SAT with hard clauses; `--max2sat` draws weighted Max 2-SAT. The regressions start with five formulas from MaxACDC's history: C22's three reproducers of MaxCDCL's memory errors, C18's refuted binary escape, and C33's failed assertion at an upper bound of 1.

A change that must not change the search also passes the identity check against WMaxCDCL 2026 (`16ed8138176d`): the same `o`, `s` and `v` lines, conflicts, decisions and propagations, seed 1.

```bash
python3 -I tools/analysis/c41_identity.py random --count 200 --seed 1
python3 -I tools/analysis/c41_identity.py ising
```

`random` runs both binaries on 200 formulas of each draw. `ising` runs the fork on the 12 Ising instances that WMaxCDCL solved within 90 s in C07's screen, against the screen's recorded runs.

C43 (21 Nov, the orientation by every soft clause; `results/raw/c43_gate/gate.log`) passed both draws (weighted, and weighted Max 2-SAT), 1,000 random instances and the 5 regressions each, seeds 1 and 2, under all 11 configurations (one new: the default with `-acdc-orient-short`); and `tools/analysis/c41_encoder_check.py` `ising`, `random` (3,794 constraints, no difference), `brute` and `maxacdc` (no difference against the MaxACDC built since C43; none between the frozen `40a3860d429f` and `-acdc-orient-short`). The unit tests of `tools/tests` pass (128, 2 skipped).

C44 (22 Nov, the pair search without the list scans; binary `4d83a77b704d`; `results/raw/c44_gate/gate.log`) passed both draws (weighted, and weighted Max 2-SAT), 1,000 random instances and the 5 regressions each, seeds 1 and 2, under all 11 configurations. The encoder is unchanged, so the encoder tests and `tools/analysis/c41_encoder_check.py` were not run; the targeted test is `tools/analysis/c44_amo_check.py` (the same output as C43's binary on three dense mpe networks, without the lines that depend on time). It passed: the same conflicts, decisions, propagations, solutions and lower-bound steps on all three; one statistics line of a hardening solver that stops in simplification differs, since it prints counters set only in `initialization()`; the time before the first lower bound falls from 66.4, 37.8 and 207.9 s to 1.2, 1.1 and 2.5 s.

## Checks

C41, step 1, the unchanged copy (21 Nov, binary `4c6966bb1bd2`).
- The identity check passed: 400 random formulas (both draws, seed 1) and the 12 Ising instances, each identical.
- The gate passed: both draws, seeds 1 and 2, 1,000 random formulas and the 5 regressions each, 0 failures.

C41, step 1, with the changes above (21 Nov, binary `06d023c34428`).
- The sanitizer sweep passed: AddressSanitizer and UndefinedBehaviorSanitizer with `halt_on_error=1`, both draws, seed 1, 500 random formulas and the 5 regressions each, 0 failures. Before the two fixes of WMaxCDCL's defects, it failed on one formula of the default draw (the read past the clause) and on formulas of the Max 2-SAT draw (the overflow).
- The identity check passed again: 400 random formulas and the 12 Ising instances, each identical. None of the changes touches the search.
- The gate passed: both draws, seeds 1 and 2, 1,000 random formulas and the 5 regressions each, 0 failures.
- The stops, on `ising2.5-150_5555`:
  - at `-cpu-lim=5` through a pipe, exit 1 with the whole report: 29 `c LB` lines and both `INTERRUPTED` lines (WMaxCDCL loses the second);
  - SIGTERM after 3 s, the same report;
  - two SIGTERMs at once, the short message;
  - SIGABRT, a crash (exit status 134) with no `INTERRUPTED` line.

C41, step 2, the encoder with weights (21 Nov, binary `19a4a5f30be9`; `tools/analysis/c41_encoder_check.py`).
- **The same clauses as C07's runs on Biq Mac's 48 Ising instances,** under MaxACDC's default switches: every instance writes exactly the hard clauses that `tools/acdcw.py` added to `<name>.acdcw.wcnf` (242,763 clauses in all), and the same constraints, kept the same way. The 12,000 constraints of the chains have more than 12 terms; 11,964 are cut, and in the other 36 (`ising3.0-300_7777` and others, whose bound is small enough for MaxACDC's count) no minimal set reaches past the 12 heaviest terms, so the clauses are the same. The encoder takes 0.14 s on `ising2.5-100_5555` and 0.42 s on `ising3.0-300_7777`.
- **The same constraints as `acdcw.py` on random weighted formulas** (`random`, both draws, seeds 1 and 2, 400 each): the same kind, literal and bound for every variable and both kinds (7,708 constraints), the same 66 dropped by the delay gate and the same ones kept, with every form written (one clause 56, plain 7,126, sequential counter 60, totalizer 302, cut 18). 0 differences.
- **The same choices as MaxACDC on unweighted formulas** (`maxacdc`, seeds 1 and 2, 400 each, two configurations, with `-acdc-delay-maxacdc` under the gate): where the two preprocessings leave the same formula (1,580 of 1,600 runs), the same constraints, and the same counts by kind, by form, of escapes by encoding, of rounds and units, of the gate's drops and of the budget's kept constraints. 0 differences. The first version cut wide constraints whose merged terms weigh 1 and 2, where MaxACDC writes a totalizer over all of them (14 differences); the cut now waits for large weights.
- **The same assignments** (`brute`, seeds 1 and 2): for every assignment of the free original variables that satisfies the hard clauses, the written clauses extend to the auxiliary variables exactly when the kept constraints hold, each cut to the terms it kept; and every escape left out is refuted by unit propagation. Five configurations: MaxACDC's default, all constraints and the cut on most constraints (`-acdc-max-terms=2`), 300 formulas each, and the first two on 150 long instances whose escapes take the chains. 551,524 assignments, 0 differences.
- **The gate passed** with ten configurations of the encoder (`tools/fuzz_configs_wmaxacdc.txt`): both draws, seeds 1 and 2, 1,000 random formulas and the 5 regressions each, 0 failures.
- **Without `-acdc-encode` the search is still WMaxCDCL's:** the identity check, 400 random formulas and the 12 Ising instances, each identical.

C41, step 3, MaxACDC's hooks into the search (21 Nov, binary `9a79b40c012e`).
- **Without `-acdc-encode` the search is still WMaxCDCL's** (the identity check, 400 random formulas and the 12 Ising instances), although the clause header changed.
- **The encoder's checks pass again** (`tools/analysis/c41_encoder_check.py`). The 48 Ising instances write the same clauses as C07's runs: their constraints need no auxiliary variable, so nothing is written out. The constraints and the gate equal `acdcw.py`'s, and the choices MaxACDC's (seed 1).
- **The same assignments after the inline elimination** (`brute`): the five configurations, seeds 1 and 2, 551,524 assignments, 0 differences. The new mechanisms run there. With all constraints, seed 1, on the long instances: 4,276 auxiliary variables written out, 1,429 kept, 78 decisions in the last phase (no conflict there, none missed), 2,751 candidate slots skipped by the elimination. On the random formulas: 1,850 written out, 664 kept, 141 decisions in the last phase (no conflict), 1,219 slots skipped. The subsumption skip met no clause on these small formulas; a skipped check cannot change an answer.
- **The sanitizer sweep passed:** MaxACDC's default, all constraints, and the cut on most constraints, both draws, seed 1, 500 random formulas and the 5 regressions each, 0 failures.
- **The gate passed:** the ten configurations, both draws, seeds 1 and 2, 1,000 random formulas and the 5 regressions each, 0 failures.
