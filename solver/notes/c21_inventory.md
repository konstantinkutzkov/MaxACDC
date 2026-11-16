# C21: the inventory of the fork's switches and hooks

Facts only, by a fresh read-only agent on 16 November 2026, at commit `377ac3a`, before the changes of C21 step 1; every line number refers to that commit. It compared `solver/maxacdc/code` with the original `solver/external/maxcdcl-2026/src/MaxCDCL2026/code` (CR stripped). Nothing was built or run. Paths are relative to `code/`; `Solver.cc` is `core/Solver.cc`, `Main.cc` is `simp/Main.cc`. A "line" is a physical line (code, comment or blank); "exclusive" lines are those only that switch reaches or declares; code used by several switches is counted once, as shared.

## What changed

- Changed files: `core/Solver.cc`, `core/Solver.h`, `core/SolverTypes.h`, `core/EliminateVars.cc`, `simp/Main.cc`, `simp/Makefile` (line 1: `EXEC = maxacdc`).
- New files: `core/AcdcNodes.cc`, `core/AcdcSample.cc`, `core/AcdcTrace.cc`, `core/AcdcUse.cc` (picked up by wildcard, `mtl/template.mk:29-30`).
- Identical to the original: `FurtherLA.cc`, `Sinz.cc`, `simp/SimpSolver.cc/.h`, `SummaryStat.cc`, `CheckErrors.cc`, `ForInc.cc`, `core/Main.cc`, `Dimacs.h`, `PrintFlags.h`, `core/Makefile`, and all of `mtl/`, `utils/` and `scipmaxsat/`.

## 1. The switches

"Enforced" means Main.cc stops with a message; "not enforced" means the switch was accepted silently and then had no effect (C21 step 1 added these checks). Status from PLAN.md's table; "Fuzz" counts the lines of `tools/fuzz_configs_maxacdc.txt` that use the switch.

| # | Switch (Main.cc line) | Type, default | What it does | Ticket(s) | Requires | Main functions and members | ≈ Lines, exclusive | Current rule | PLAN status | Fuzz |
|---|---|---|---|---|---|---|---|---|---|---|
| 1 | `-acdc-count` (212) | bool, false | At each bound conflict, counts the refuted literal p and evaluates C(p) after the backjump; prints `c acdc-count{…}`; search unchanged | C04 s1 | none | `c04Init`, `c04Observe`, `c04Print` (9450-9550); members Solver.h:653-661 | 138 | no | C04 open (to review after C17) | 1 |
| 2 | `-acdc-fixed` (217) | bool, false | C(ℓ_v) for each variable in no hard clause and no soft clause of more than 2 literals; checked in `propagate()` during `lPropagate()`; temporary reasons (C12), two-way check (C12 s2), negative bound fixes ℓ_v (C16 s6) | C04 s2, C12, C16 s6 | excludes `-acdc-encode` (enforced) | `pcInit` (9561-9749); `pcNewClause`, `pcFileReason`, `pcFreeClause`*, `pcFreeReasons`, `pcFlushConflicts`, `pcDropAll`, `pcCheck`, `pcPropagateLit`, `pcCheckPref`, `pcPrint` (11607-11888); shared `pcGone`, `pcEvent`; members Solver.h:672-715 | 465 (C04 s2 216, C12 88, two-way 43, C16 s6 42 of the appended block) | no | C04 open; C12, C16 closed | 26 |
| 3 | `-acdc-dump` (222) | bool, false | In `pcInit`, prints the level-0 literals, gone variables and each variable's constraint or why it has none | C04 s3 | `-acdc-fixed` (not enforced) | `pcDump`; code 9620-9634, 9642-9644, 9669-9675, 9748 | 32 | no | C04 open | 0 |
| 4 | `-acdc-keep-reasons` (226) | bool, false | Reasons and conflicts become learnt local-tier clauses, as before C12 | C12 | `-acdc-fixed` (not enforced) | `pcKeep`; code 11613-11621, 11746, 11765, 11842 | 22 | no | C12 closed | 4 |
| 5 | `-acdc-one-way` (231) | bool, false | Skips `pcCheckPref`: checked only when ℓ_v is false, never forces ℓ_v | C12 s2 | `-acdc-fixed` (not enforced) | `pcOneWay`; test at 11794 | 9 | no | C12 closed | 7 |
| 6 | `-acdc-clauses=N` (236) | int, 0 | A constraint whose family has at most N clauses is written as permanent hard clauses and leaves the check (ceiling 3,000,000 clauses) | C14 (a) | `-acdc-fixed` (not enforced) | `pcWriteFamily` (10448-10481), `pcCovers` (10430), `PC_FAMILY_CEILING`; members Solver.h:722-724 | 89 | no | C14 open (to review after C17) | 7 |
| 7 | `-acdc-lookahead` (242) | bool, false | Running counts of true terms in the lookahead's first phase, rules K1-K3 with temporary explanations; marks contradictions that used a constraint | C13 s1-3 | `-acdc-fixed` (not enforced) | `lkInit` … `lkPropagateLit` (9751-10229), `LkGuard` (6467-6473), `lkSee`; members Solver.h:862-909, 1070-1080 | 438 | no | C13: no net gain (11 Nov), open questions | 12 |
| 8 | `-acdc-lookahead-check=N` (247) | int, 0 | Checks Lemma L at run time (explanations always, counts and fixpoint every N-th time); aborts on a violation | C13 s4 | `-acdc-fixed -acdc-lookahead` (enforced) | `lkRequire`, `lkCheckCounts`, `lkCheckExplanation`, `lkCheckFixpoint` (9935-10053) | 152 | no | C13 | 5 |
| 9 | `-acdc-trace=<file>` (253) | string | gzip trace of the lookahead's contradictions | C13 s7a | `-acdc-fixed -acdc-lookahead` (enforced) | all of AcdcTrace.cc | 292 | no | C13 | 1 |
| 10 | `-acdc-rename-map` (259) | bool, false | Keeps master constraints and rebuilds the working copy through `rpr` after MaxCDCL's substitutions, elimination and restore | C16 | `-acdc-fixed` (enforced) | `pcTranslate`, `pcBuildOne`, `pcBuildAct`, `pcRebuild` (10248-10361), `pcEvent`*; members Solver.h:1097-1137 | 215 | no | C16 closed | 12 |
| 11 | `-acdc-use=<file>` (265) | string | Counts the uses of each clause written at the start; writes the file at the end | C15 s1, C20 s1 | (`-acdc-fixed` and `-acdc-clauses`) or `-acdc-encode` (enforced); the help text named only the first case (fixed in C21 step 1) | AcdcUse.cc; `useCount`, `useIdOfCRef`, `useCallBegin`; members Solver.h:932-980; C20: `EncCon`, `encCons`, `encCurOwner`, `encBufOwner` | 253 (C15) + 66 (C20; 42 of them run with `-acdc-encode` alone) | no | C15 parked; C20 open | 2 |
| 12 | `-acdc-sample=k` (271) | int, 0 | SpaceSaving summary of the clauses the check creates; frequent ones stored as CORE learnt clauses | C15 | `-acdc-fixed` (enforced); not with `-acdc-clauses` (enforced) | AcdcSample.cc (20 `smp*` functions); members Solver.h:993-1047 | 586 | no | C15 parked | 3 |
| 13 | `-acdc-sample-kb=KB` (277) | int, 4096 | Caps the sample's memory | C15 | `-acdc-sample` (not enforced) | `smpCapKB` | 5 | no | C15 parked | 1 |
| 14 | `-acdc-nodes=<file>` (281) | string | Writes the true original literals before each decision (up to 50,000 lines) | C08 s1 | `-acdc-fixed` (enforced) | AcdcNodes.cc | 79 | no | C08 parked | 1 |
| 15 | `-acdc-encode` (287) | bool, false | Writes every free variable's Lemma 2.4′ constraint as permanent clauses after level-0 simplification (unit, one clause, plain family, sequential counter or totalizer); auxiliary variables inlined, decided last, kept out of elimination; long clauses of ours kept out of subsumption | C17, C18 s3-7c | excludes `-acdc-fixed` (enforced) | `encInit`, `encPrint`, `encAddClause`, `encNewAux`, `encInline`, `encFlush`, `encCompNext`, statics (10483-11605); members Solver.h:735-763, 821-848; `savedClauseAcdc`; the `Clause::acdc` bit | 974 | yes | C17 open (highest priority); C18 open | 7 |
| 16 | `-acdc-budget=k` (292) | double, 0 | Keeps constraints in the chosen order while the estimates fit k × (hard + soft clauses); first fit | C20 s3 | `-acdc-encode` (enforced) | `estimate` lambda (11116-11150), `encGteNode` (10815-10839), the fill loop (11202-11211) | 87 (64 shared with max-delay) | yes | C20 open | 5 |
| 17 | `-acdc-max-delay=D` (296) | int, −1 | Drops constraints whose delay exceeds D | C20 s4 | `-acdc-encode` (enforced) | `delay` lambda (11151-11157), the gate (11194-11198) | 24 | yes | C20 open | 4 |
| 18 | `-acdc-order-delay` (300) | bool, false | Orders candidates by delay first | C20 s4 | help: `-acdc-budget`; enforced: only `-acdc-encode` (C21 step 1 now requires the budget) | `encOrderDelay`; key at 11199 | 5 | yes | C20 open | 4 |
| 19 | `-acdc-order-degree=±1` (303) | int, 0 | After the delay, orders by the mean degree in short hard clauses | C20 s5 | as row 18 | `hdeg`, `degreeKey` (11163-11186) | 35 | yes (−1) | C20 open | 3 |
| 20 | `-acdc-delay-log` (307) | bool, false | Gate at max(D, ⌊log2 n⌋) | C20 s6 | `-acdc-max-delay` (enforced) | code 11159-11160 | 15 | no | C20 open | 1 |
| 21 | `-acdc-dummy-long` (310) | bool, false | Debug control: an inert clause of the same length per one-clause constraint the gate drops | C20 (MANN_a45 control) | `-acdc-max-delay` (enforced) | `dummyLens`, the dummy block (11490-11545) | 49 | no | C20 open | 0 |
| 22 | `-acdc-dummy-model=<file>` (314) | string | With `-acdc-dummy-long`: inert clauses in the polarity of the unit soft clauses, one literal true in the given solution | C20 (control) | `-acdc-dummy-long` (not enforced) | code 11500-11520, 11530-11532, 11537 | 35 | no | C20 open | 0 |
| 23 | `-acdc-gate-hard-only` (318) | bool, false | Delay gate and order by delay only when the formula has hard clauses | C20 s6 | `-acdc-max-delay` (enforced) | `gateOn` (11161-11162, 11199) | 16 | yes | C20 open | 2 |
| 24 | `-acdc-encode-dump` (322) | bool, false | Prints the last round's formula, constraints, escapes left out and clauses written | C18 | `-acdc-encode` (enforced) | `encDump`; code spread over 10751-11579 | 56 | no | C18 open | 0 |

An asterisk marks shared code. Shared buckets: native generation 99 lines (`pcGone`, `pcEvent`, the `c acdc-rename` print, `lkPremiseExists`, `hookOn`); C20 24 lines (selection scaffolding, Main.cc:411-414, two `encPrint` lines, `#include <tuple>`).

## 2. The hooks into MaxCDCL's functions

"Runs with no switch": "test" is a flag test only; "call" a call into a fork function that returns at once; "work" means something happens. "Hot": propagation, the lookahead, conflict analysis.

### Solver.cc

| Original function | Fork line | What the hook does | Guard | Runs with no switch | Hot |
|---|---|---|---|---|---|
| `eliminateEqLits_` | 1890 | `smpAfterElim()` | `smpOn` | test | no |
| `eliminateEqLits_` | 1891 | `if (!pcEvent(1)) return false;` (C16 event; rebuild with `-acdc-rename-map`) | none at the call; `pcEvent` returns at once if `!pcOn` | call | no |
| `moreEliminateEqLits` | 1976 | `smpCollect(false)` | `smpOn` | test | no |
| `subsumeClauses` | 2117 | `&& !acdcSkipSbsm(dr)`: our clauses longer than 7 are no candidates | the clause's `acdc` bit | work: a header-bit read per candidate | no |
| `backwardSubsume` | 2215 | `smpCollect(true)` | `smpOn` | test | no |
| `cancelUntil` | 2827 | `pcFreeReasons(blevel)` | `pcOn` | test | per backjump |
| `cancelUntil` | 2828-2831 | resets `encCompCursor`, `encCompLevel` | `encOn` | test | per backjump |
| `pickBranchLit` | 2852-2860 | when the heap is empty, `encCompNext()` | `encOn` | test, empty heap only | no |
| `reduceClause` | 2886-2888 | returns at once for a `pcTemp` clause | `pcOn` | test | yes |
| `analyze` | 3005, 3041, 3079 | `clauseUse(cr, USE_MS)` | `hookOn` | test (3079 per resolved reason) | yes |
| `uncheckedEnqueue` | 3247 | `useCount(...)` | `useOn` | test per assignment | yes |
| `propagate` | 3635-3637 | `pcPropagateLit(p)` | `pcArmed` | test per propagated literal | yes |
| `analyzeSoftConflict` | 3885 | `clauseUse(confl, USE_MS)` | `hookOn` | test per reason | yes |
| `lPropagate` | 4526, 4532, 4549 | `pcArmed = pcOn;` and `pcArmed = false;` | none | work: 3 stores per call | yes |
| `collectAssumedLits` | 4579 | `lkSee(rc)` | `lkInCall` | test per reason | yes |
| `simplelookback` | 4610, 4614 | `lkBinMine`, `lkSee(c)` | `lkBinMine`, `lkInCall` | tests | yes |
| `search` | 5298-5301 | no `lookahead()` in the last phase of auxiliary decisions | `encOn && encInComp()` | test per iteration | search loop |
| `search` | 5312, 5313 | `encCompConflicts++`; `useAtConflict()` | `encOn`; `useOn && !encOn` | tests per conflict | search loop |
| `search` | 5331-5339 | two locals; the literal a bound conflict refutes | `c04Count` | work: 2 locals and a test per conflict | search loop |
| `search` | 5366, 5372 | `pcFlushConflicts()` | `pcOn` | test per conflict | search loop |
| `search` | 5428-5429 | `c04Observe(…)` | `c04P != lit_Undef` | test per conflict | search loop |
| `search` | 5474, 5495 | `smpLevel0()`, `smpDecay()` | `smpOn` | tests | no |
| `search` | 5588 | `fflush(stdout)` after each `o` line | none | work | no |
| `search` | 5607-5610 | `hardenFromQuasiSoftConflict()` at UB = 1 | `pcOn && UB == 1` | test | no |
| `search` | 5680 | `nodesWrite()` | `nodesOn` | test per decision | search loop |
| `uncheckedEnqueueForLK` | 5732-5737 | `USE_LK_AUX` or `clauseUse(from, USE_LK_FORCED)` | `hookOn` | test per lookahead assignment | yes |
| `propagateForLK` | 5911-5917 | `lkPropagateLit(p, further)` | `lkInCall && …` | test per propagated literal | yes |
| `propagateForLK` | 5937-5938 | `lkCheckFixpoint()` | `lkCheck` | test per call | yes |
| `lookbackResetTrail` | 6013-6086 | `lkBinMine`, `lkSee`, `clauseUse(…, USE_LK_CORE1/2)` | `lkBinMine`, `lkInCall`, `hookOn` | tests | yes |
| `analyzeQuasiSoftConflict` | 6277 | `clauseUse(confl, USE_MS)` | `hookOn` | test per reason | yes |
| `lookahead` | 6442-6445 | `useCallEnd()` | `useOn` | test | yes |
| (file scope) | 6467-6473 | `struct LkGuard` (ctor `lkBegin`, dtor `lkEnd`) | none | none | none |
| `lookahead_` | 6478 | `useCallBegin()` | `useOn` | test per call | yes |
| `lookahead_` | 6601 | `LkGuard`: `lkBegin()` and `lkEnd()` | `lkActive`, inside both | 2 calls per lookahead call | yes |
| `lookahead_` | 6611-6693 | `traceSync`, `traceContradiction` | `pcTraceOn` | tests | yes |
| `lookahead_` | 6620, 6653, 6694 | `lkContradiction()` | `lkActive`, inside | call per contradiction | yes |
| `lookahead_` | 6654, 6695 | `lkReset()` | no flag test at all | work: copies empty vectors, loops over empty lists, per contradiction | yes |
| `lookahead_` | 6709, 6747 | `lkUbCut()` | `lkActive`, inside | call | yes |
| `lookahead_` | 6737 | `lkEnd()` before `furtherLookahead`; `~LkGuard` calls it again | `lkActive`, inside | call | yes |
| `addHardClausesForSoftClauses` | 6807-6809 | `c04Init`, `pcInit`, `encInit` | the three flags | 3 tests, once | no |
| `cancelUntilBeginning` | 6942-6946, 7011, 7043-7044, 7056-7057 | `pcDropAll`; cursor reset; `pcEvent(3)`; restores the `acdc` bit; `useRestore`, `smpRestore` | `pcOn`, `encOn`, none, none, `useOn`/`smpOn` | tests, a call, and a vector read per rebuilt clause | no |
| `initialization` | 8537, 8543 | `savedClauseAcdc.push_back(...)`; `useSave()` | none; `useOn` | work once; test | no |
| `solve_` | 8620, 8659, 8689 | `useSearchStart()`; `fflush` (SCIP builds only); `traceStart()` | `useOn`; none; `pcTraceOn` | tests | no |
| `relocAll` | 9299, 9300, 9347-9348 | `pcFlushConflicts()`; `lkFlush()`; `useReloc`, `smpReloc` | `pcOn`; none; `useOn`, `smpOn` | test; a call over an empty list; tests | no |

### EliminateVars.cc, SolverTypes.h, simp/Main.cc, simp/Makefile

| Original function | Fork line | What the hook does | Guard | Runs with no switch | Hot |
|---|---|---|---|---|---|
| `buildElimHeap` | EliminateVars.cc:1240-1246 | skips our auxiliary variables | `encIsAux(v)` (tests `encOn` first) | test per candidate | no |
| `eliminate` | EliminateVars.cc:1360, 1483 | `smpCollect(false)`, `smpAfterElim()` | `smpOn` | tests | no |
| `eliminate` | EliminateVars.cc:1484 | `if (!pcEvent(2)) return false;` (last return only) | none at the call | call | no |
| `simplesubsumeClauses` | EliminateVars.cc:1796 | `&& !acdcSkipSbsm(dr)` | the `acdc` bit | work: a bit read per candidate | no |
| `Clause` header | SolverTypes.h:161-162 | `lbd` from 23 to 22 bits; a 1-bit `acdc` field; the header size is unchanged | none | always | n/a |
| `Clause` constructor, `reloc` | SolverTypes.h:203, 387 | sets and copies the `acdc` bit | none | work | allocation, GC |
| `SIGINT_exit` | Main.cc:158-161 | `c04Print`, `pcPrint`, `encPrint`; `fflush(stdout)` | the flags; none | tests; work | no |
| `main` | Main.cc:212-325, 342-422, 438, 486, 565-567 | 24 options; their checks; `signal(SIGTERM, …)`; flush after `-init-ub`'s `o` line; prints before the `s` line | none / the flags | work | no |
| (build) | simp/Makefile:1 | `EXEC = maxacdc` | none | always | n/a |

Not inlined across translation units: `pcEvent(2)` from EliminateVars.cc (no LTO). Whether `-O3` inlines `pcEvent`, `lkReset`, `lkFlush`, `lkBegin`, `lkEnd`, `lkContradiction` and `lkUbCut` cannot be told without building. Functions with no hook: `simplify()`, `garbageCollect()` (only through `relocAll`), `reduceDB*`, `newDecisionLevel`, `attachClause`, `simplifyLearnt`, all of Sinz.cc; FurtherLA.cc is unchanged but calls the hooked `propagateForLK`, `uncheckedEnqueueForLK` and `lookbackResetTrail`.

## 3. Differences that no switch guards

1. SIGTERM (Main.cc:438): the original is killed by it; the fork prints `c *** INTERRUPTED ***`, the summary statistics at verbosity > 0, flushes and exits with status 1.
2. A flush at a signal (Main.cc:161): the original's `_exit` loses buffered stdout.
3. `o` lines are flushed when printed (Solver.cc:5588, Main.cc:486, Solver.cc:8659 in SCIP builds).
4. `--help` has a section `MAXACDC OPTIONS:` with 24 options.
5. The binary is named `maxacdc`.
6. The `lbd` field has 22 bits instead of 23 (SolverTypes.h:161): values of 2^22 or more are stored modulo 2^22 instead of 2^23. Whether any instance reaches 4,194,304 cannot be told statically.

Work that runs with no switch but changes no result: the `acdc` bit (cleared, copied, saved and restored); `acdcSkipSbsm` per subsumption candidate; `encIsAux` per elimination candidate; three `pcEvent` calls; `lkFlush` in `relocAll`; `lkReset` twice per phase-1 contradiction, with no flag test; `lkBegin`/`lkEnd`, `lkContradiction`, `lkUbCut` as calls that test `lkActive`; three `pcArmed` stores per `lPropagate`, tested per propagated literal; two locals per conflict; every flag test of the hook table; the 24 options copied into the solver; a larger `Solver` object. The only cost figure documented: FORK.md says the tests of `-acdc-use` cost 0.25 to 0.6% more instructions with the switch off (`p2500`, seed 1).

What does not differ: no fork assert runs without a switch, and no original assert was removed or changed; the 7 deleted lines are each replaced by an extended version; no MaxCDCL option, default or the Solver constructor changed; by reading only, none of the above changes MaxCDCL's search, apart from the `lbd` width for values of 2^22 or more.

## 4. Dead code and shared code

- No unreachable function: every fork function has a call site that some switch reaches.
- Switches accepted with no effect (before C21 step 1): `-acdc-dump`, `-acdc-keep-reasons`, `-acdc-one-way`, `-acdc-clauses` and `-acdc-lookahead` without `-acdc-fixed`; `-acdc-clauses` with `-acdc-encode`; `-acdc-sample-kb` without `-acdc-sample`; `-acdc-dummy-model` without `-acdc-dummy-long`; `-acdc-order-delay` and `-acdc-order-degree` without `-acdc-budget`; and Main.cc:412's message named three of the four switches its condition covers.
- Branches no configuration reaches: AcdcSample.cc:85; Solver.cc:11604 (`!pcOn` always true there); Solver.cc:11038 (the `"fixed"` kind is never printed); Solver.cc:10911 (`units` empty until 11562); AcdcTrace.cc:96, 114, 138, 187 (guards that cannot fire in the call order).
- Branches meant never to run, each with `assert(false)` and a counter that stays 0: `lkReset` (9874-9878), `pcFreeReasons` (11651-11655), `pcInit` (9719-9723), `pcEvent` (10407-10409). Related: `encCompNext`'s second pass (10711-10724, counter `comp_missed`) has no assert; `lkInit` exits the run on inconsistent data (9807-9810).
- Code whose result is not used: the C20 owner bookkeeping runs in every `-acdc-encode` run, read only with `-acdc-use`; with `-acdc-encode -acdc-use`, `useAtConflict` is never called, so the file gets no `L` lines; with `-acdc-sample` alone, `clauseUse(…, USE_LK_FORCED)` does nothing; `lkSee` does nothing in the lookahead's second phase; with `-acdc-fixed` but no `-acdc-rename-map` the C16 counters are still counted and printed.
- Shared code: `pcGone`, `pcTemp` and the lastPoint-0 tag, `pcFreeClause`, `pcEvent`, `pcPrint`, `pcInit`, `pcRebuild`, `pcCheck`/`pcCheckPref`, `lkPremiseExists`/`lkCollect`/`lkChoose`, `pcBuildOne`, `lkUsed`/`lkBinMine`/`lkReasons`/`lkConfl`, `hookOn`/`clauseUse`, the `use*` functions (C15 and C20), `encIsAux`, `encPlainCount`/`encGcd`, `estimate`/`encGteNode`, the selection scaffolding, `encDelayBound`, `encAddClause`.
- Similar code in more than one copy: `pcCovers` and `encCovers` (the same enumeration of minimal covers); `smpFamily` and `encPlainCount` (dynamic programs that count covers); three reductions of clauses by the level-0 assignment (`c04Init`, `pcInit`, `encInit`); four ways to print literals in DIMACS form; the totalizer (`gte` lambda and `encGteNode`); the form-size computation (`estimate` and the writing loop).

## 5. Totals

| File | Added | Deleted |
|---|---:|---:|
| core/Solver.cc | 2,591 (2,444 appended at 9445-11888; 147 in 63 hunks inside 26 original functions) | 4 |
| core/Solver.h | 497 | 0 |
| core/SolverTypes.h | 7 | 1 |
| core/EliminateVars.cc | 11 | 1 |
| simp/Main.cc | 204 | 0 |
| simp/Makefile | 1 | 1 |
| core/AcdcNodes.cc | 56 | new |
| core/AcdcSample.cc | 488 | new |
| core/AcdcTrace.cc | 243 | new |
| core/AcdcUse.cc | 175 | new |
| **Total** | **4,273** | **7** |

| Generation | Lines |
|---|---:|
| C04 step 1, `-acdc-count` (does not need `-acdc-fixed`) | 138 |
| (a) the native constraints, `-acdc-fixed` and the switches that need it (C04 to C16) | 2,736 |
| (b) the encoder, `-acdc-encode` and `-acdc-encode-dump` (C17, C18) | 1,030 |
| (c) C20's selection and measurement switches | 356 |
| No switch: flushes, SIGTERM, includes, the Makefile | 13 |

The current rule reaches about 1,200 of the 4,273 added lines (the encoder 974, the five selection switches 167, shared C20 lines 24, the owner bookkeeping 42); the hooks of generation (a) still run there as flag tests. Not determined: whether the compiler inlines the no-op calls, the real cost of the unguarded tests, and whether any instance reaches `lbd` values of 2^22 or more.
