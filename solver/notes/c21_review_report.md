# C21 — independent review of MaxACDC

Reviewed 16 November 2026; revised after a deeper second pass focused on optimization. Target: `377ac3a75b89764018f378547ec00679b3e386a1`, `main`.

## Summary

1. Keep the integration/correctness findings below; several now have uncommitted fixes, which this commit-based review does not certify.
2. Reliable header dependencies, original-input model validation, and safe timeout reporting remain the most important foundations.
3. The first review overemphasized encoder startup: archived slow runs spend milliseconds encoding and seconds in propagation/search.
4. Guard legacy lookahead cleanup when inactive and avoid its duplicate end reset; temporary compiled checks confirm unnecessary work.
5. A triangular sequential counter removes impossible cells; exhaustive small checks pass, but final clause and search savings need measurement.
6. Use exact unit-weight cost formulas and cache normalized encoding plans; preserve selection ties and emitted ordering.
7. Remove avoidable candidate copies, repeated clause sorting, retained construction buffers, and disabled profiling metadata.
8. Work counters also schedule search and contain an inherited scan-count inconsistency; do not silently “fix” them as passive instrumentation.
9. Test reproducible LTO/PGO builds before considering new libraries or static linking; no speedup is established here.
10. Added 102 paired solver comparisons, 2,016 cost checks, and 6,152 counter-extension assignments; no benchmarks or repository code changes.

## Scope and evidence

All file references below are relative to `/Users/konstantin.kutzkov/Desktop/Code/MaxACDC`. Unless otherwise stated, they refer to the reviewed commit. **Checked** means counted, compiled, or executed here; **Inspected** means supported by source inspection; **Judgment** identifies a design recommendation rather than an observed failure. Impact is relative to this research workflow, with findings ordered within each question. Effort is implementation effort, excluding a long experimental campaign.

I compared the fork's tracked C++ sources, headers, and build files against the supplied original MaxCDCL 2026 tree, normalizing CRLF for comparison. The C++ changes are 4,272 added lines and 6 removed lines across nine files, including four new `Acdc*.cc` files. The other tracked build change is the executable name. `mtl/template.mk` is inherited unchanged. Generated objects and `simp/depend.mk` were excluded from this accounting.

The first pass started with the reported `solver/PLAN.md` change and untracked brief. During the second pass, HEAD remained `377ac3a`, but implementation and tooling edits were present in the working tree. I inspected those diffs only to distinguish already-started fixes from outstanding recommendations. They appear to address Q1.3 (comments/entry point), Q2.1 (header dependencies), Q2.2 (seed checking), Q2.3 (resume manifests), Q2.4 (option dependencies), the explicit known-failure coverage part of Q3.1, and the gate-order part of Q4.1. **These are observations of intended fixes, not a validation or approval of those uncommitted changes.** The findings and source lines below remain anchored to the requested commit; the known model defect and unsafe signal reporting are not resolved by those edits.

No solver source, binary, test, result, or configuration was changed in the repository by this review. Only this report is written there. First-pass builds used a temporary copy under `/private/var/folders/2q/c_k8_bys7v72nn5b5pr3zm9r0000gn/T/c21-review-ih8_94ae`. The second pass extracted the exact commit into `/var/folders/2q/c_k8_bys7v72nn5b5pr3zm9r0000gn/T/c21-second-f62l3dkd`, built it there, and made the explicitly described temporary instrumentation/prototypes there. Second-pass solver regression subprocesses were limited to two seconds. The later working-tree `solver/notes/c21_inventory.md` was consulted as a cross-reference; the cleanup finding was independently checked in source, optimized machine code, and execution. No subagents were used for this review.

The optimization section replaces the first pass's prioritization and expands its evidence. Its findings explicitly distinguish a source-level opportunity, a checked structural saving, and a demonstrated end-to-end speedup; **none of the proposed speedups has been benchmarked**.

## 1. Is there unnecessary or obsolete code?

### Q1.1 — Medium: separate the experimental implementations from the solver's central class

**Where:** `solver/maxacdc/code/core/Solver.cc:9445`, `solver/maxacdc/code/core/Solver.cc:10841`, `solver/maxacdc/code/core/Solver.h:648`; historical switches at `solver/maxacdc/code/simp/Main.cc:226`; maintained comparisons at `solver/tools/fuzz_configs_maxacdc.txt:7`.

**What / why:** `Solver.cc` has grown from 9,301 to 11,888 lines; `Solver.h` from 1,757 to 2,254. `encInit()` alone spans 740 lines, combining formula reduction, probing, constraint construction, selection, several encodings, a dummy-clause experiment, and installation. The older propagation, lookahead, sampling, and renaming implementations are still reachable through documented switches and tests. They are not dead code merely because C20 uses the encoder. Nevertheless, maintaining all their state and hooks in the central solver increases the amount a reviewer must understand for any change.

**Suggested change:** first extract encoder construction/selection/emission into an `AcdcEncode` implementation, and the legacy constraint/lookahead implementation into separate source files, following the existing `AcdcUse.cc` precedent. Group feature state into explicit structures. Keep narrow lifecycle hooks in `Solver`; avoid introducing virtual dispatch in propagation. Establish which historical comparisons still need same-binary reproduction before retiring their switches. Retire only with an archived commit, configuration, and regression history.

**Evidence:** Checked line counts and all 35 configurations in the configuration file; inspected call sites. The proposed boundaries are a judgment. **Effort:** medium for source extraction; large for a complete state/ownership redesign, which is not necessary as a first step.

### Q1.2 — Medium: consolidate duplicated encoding cost logic

**Where:** `solver/maxacdc/code/core/Solver.cc:10815`, `solver/maxacdc/code/core/Solver.cc:11116`, `solver/maxacdc/code/core/Solver.cc:11316`, `solver/maxacdc/code/core/Solver.cc:11415`.

**What / why:** `encGteNode()` and the nested `gte/node` implementation independently enumerate the same totalizer structure. The selection estimator and emitter also duplicate normalization and form-cost selection. A future change can make the budget select according to one implementation while encoding according to another. Separate Python reference implementations are useful independent oracles; duplicating the same production C++ logic has less value.

**Suggested change:** introduce a normalized constraint/encoding-plan result with the form and cost information needed by selection and emission. Share the C++ structural enumeration, with a counting sink and a clause-emitting sink if appropriate. Keep the Python oracle independent. Preserve iteration order and tie-breaking so this refactor does not inadvertently change the search.

**Evidence:** Inspected both implementations. No disagreement in their current output was demonstrated. **Effort:** medium. See Q4.1 for the associated performance opportunity.

### Q1.3 — Low: remove stale stage comments and provide a usable fork entry point

**Where:** `solver/maxacdc/code/core/Solver.cc:9751`, `solver/maxacdc/code/core/Solver.h:849`, `solver/maxacdc/code/core/Solver.cc:11207`, `solver/maxacdc/README.md:3`, `solver/maxacdc/FORK.md:95`.

**What / why:** the lookahead initialization still says “Nothing reads it yet” although `lkBegin()` and propagation read it. The selection-loop comment says later candidates are all as large, which is no longer generally true when delay or degree comes first. The preserved upstream README directs users to `./tools/build.sh` and `bin/`, which the fork deliberately does not include. `FORK.md` explains the real build, but is predominantly a chronological development record.

**Suggested change:** update local comments to describe current invariants; leave chronology in the notes/history. Add a clearly marked fork quick-start and link to the preserved upstream instructions. Keep the useful explanations about temporary reasons, preprocessing, and canonical auxiliary assignments.

**Evidence:** Inspected; documentation discrepancy is direct, its maintenance impact is a judgment. **Effort:** small.

## 2. Best practices, organization, and comments

The code is substantially commented, and many comments explain *why* an otherwise surprising integration decision is necessary. The main weakness is organization and enforcement of contracts, rather than lack of explanation. The brute-force harness checks both objective and model, and the encoder test checks extension equivalence rather than merely matching clause counts (`solver/tools/fuzz.py:168`, `solver/tools/check.py:59`, `solver/tools/analysis/c18_encode_test.py:145`). These are worth preserving.

### Q2.1 — High: header dependencies allow inconsistent binaries

**Where:** `solver/maxacdc/code/mtl/template.mk:29`, `solver/maxacdc/code/mtl/template.mk:126`, `solver/maxacdc/code/mtl/template.mk:153`.

**What / why:** the dependency recipe generates dependencies for `simp/*.cc`, then appends dependency files from other directories only if those files already exist. A fresh build does not generate dependencies for the core translation units. Because the fork adds substantial state to `Solver.h`, rebuilding only `Main` and `SimpSolver` after a header edit can combine incompatible class layouts. The documented instruction to clean first mitigates this but is easy to miss.

**Suggested change:** generate a dependency file while compiling **every** translation unit, for every object variant, using compiler dependency generation such as `-MMD -MP -MF ... -MT ...`. Include those files and remove them in `clean`. Also ensure changing build flags invalidates the appropriate objects, through build directories or a configuration stamp. A build-system replacement is not required. This follows the per-source dependency approach described in the [GNU make manual](https://www.gnu.org/software/make/manual/html_node/Automatic-Prerequisites.html).

**Evidence:** Checked after a clean temporary build: `make -n -W ../core/Solver.h` schedules the three `simp` objects and relinking, but no `core/Solver.o`, `Acdc*.o`, or other core object. This is an inherited build defect amplified by the fork, not a newly introduced makefile defect. **Effort:** small to medium.

### Q2.2 — Medium: the Python consistency check discards earlier seeds

**Where:** `solver/tools/run.py:365`, particularly `solver/tools/run.py:368`.

**What / why:** optimal costs are collected into a dictionary keyed only by configuration. Multiple seeds for the same configuration overwrite each other. Two completed runs of one configuration can claim different optima without triggering the promised consistency failure. This affects the general runner; it is not the separate C19 runner's implementation.

**Suggested change:** compare the costs of all completed rows, retaining configuration and seed only as diagnostic labels. Validate missing objective values explicitly. Add a small regression with one instance, one configuration, and two seeds claiming different costs.

**Evidence:** Checked by calling `run.check` with two `OPTIMUM FOUND` rows for the same instance/configuration, seeds 1 and 2, costs 1 and 2: it returned `[]`. No solver or benchmark was needed. **Effort:** small.

### Q2.3 — Medium: resuming an experiment can mix flags under one label

**Where:** `solver/tools/analysis/c19_progress.py:91`, `solver/tools/analysis/c19_progress.py:99`, `solver/tools/analysis/c20_sample.py:77`, `solver/tools/analysis/c20_sample.py:83`.

**What / why:** these runners reject a changed binary hash for an existing label, but do not reject changed flags. Completion keys contain only instance/seed (or instance for C20). Resume a partially completed label with the same binary and different `--flags`, and remaining rows use a different configuration; a complete label silently does no new work. Individual CSV rows retain configuration strings, but the comparison tools treat the label as a configuration.

**Suggested change:** persist an immutable run manifest containing binary hash, parsed argument vector, seeds, limits, and instance-set identity; validate it before resuming. Share this small mechanism between experiment scripts, and use `shlex.split` for argument strings. Do not rewrite all historical scripts merely for uniformity.

**Evidence:** Inspected selection and resume paths; no experiment was executed or altered. **Effort:** small to medium.

### Q2.4 — Low: reject options that silently do nothing

**Where:** `solver/maxacdc/code/simp/Main.cc:343`, `solver/maxacdc/code/simp/Main.cc:350`, `solver/maxacdc/code/simp/Main.cc:399`.

**What / why:** dependency validation exists for several newer switches but not consistently for older ones. `-acdc-lookahead`, `-acdc-clauses=3`, and `-acdc-keep-reasons` are accepted without `-acdc-fixed`, produce no ACDC statistics, and run the baseline. That can invalidate an experiment through a command-line omission without an error.

**Suggested change:** centralize option validation and reject ineffective feature combinations, including dependencies for dump/one-way/keep-reasons/clauses/lookahead and the dummy-model option. Print the effective ACDC configuration once in machine-readable form. Preserve explicitly meaningful combinations.

**Evidence:** Checked all three example commands against a four-clause temporary instance: each exited 30 and emitted no ACDC statistics. **Effort:** small.

## 3. Is the integration into MaxCDCL clean?

The current encoding route is a sensible integration direction: constraints enter before the soft-literal conversion (`solver/maxacdc/code/core/Solver.cc:6807`) and become ordinary hard clauses through the existing allocator and watches (`solver/maxacdc/code/core/Solver.cc:10761`). The fork explicitly preserves its clause tag across save/restore (`solver/maxacdc/code/core/Solver.cc:7043`, `solver/maxacdc/code/core/Solver.cc:8537`) and handles auxiliary completion separately. A compiled size probe found `sizeof(Clause) == 16` in both original and fork, so the new tag did not enlarge each clause header on this platform.

### Q3.1 — High: retain a failing regression/configuration pair and validate release models

**Where:** `solver/maxacdc/FORK.md:138`; `solver/tests/regressions_maxacdc/exit-acdc_encode_acdc_budget_0_5-s1-i850.wcnf:1`; `solver/tools/fuzz_configs_maxacdc.txt:35`; `solver/maxacdc/code/simp/Main.cc:597`; integration boundary `solver/maxacdc/code/core/Solver.cc:10761`.

**What / why:** the documented budget-0.5 defect remains reproducible at this commit. On its saved input, the standard build aborts in the final original-input checker. The release build exits 30 and prints `o 2`, `s OPTIMUM FOUND`, `v 011001000`; that assignment costs **3**, while brute force confirms optimum **2**. The normal configuration list includes budget 1, but not the failing budget 0.5. Replaying the input under other configurations therefore does not keep this particular failure visible.

The supplied upstream-style hard-clause reproducer also produces an invalid model with the fork's release binary **without ACDC switches**. `FORK.md` reports reproducing it in the original solver; I did not independently build the original executable or trace the root cause. This is a known underlying interaction exposed by the fork, not a newly discovered flaw in the encoding proof. The current C20 configuration passed the selected checks; that does not establish that it can never reach the same underlying defect.

**Suggested change:** track the input **and flags** as an explicit known-failure test, with an unexpected-pass signal when fixed. Resolve or isolate the underlying model reconstruction/elimination issue. In the meantime, verify completed models against the original input in experiment tooling, and retain a checked build configuration when comparing release performance. Do not treat an exit code and the last `o` line alone as evidence of a valid solution. Simply moving an assert-based checker outside `#ifndef NDEBUG` is insufficient: release validation needs an explicit failure result.

**Evidence:** Checked both build variants on the failing input, independently evaluated the printed assignment and brute-force optimum, and checked the no-switch hard-clause reproducer. **Effort:** small for explicit known-failure coverage and external model validation; root-cause repair uncertain, likely medium or larger.

### Q3.2 — High: timeout reporting runs unsafe operations over mutable solver state

**Where:** `solver/maxacdc/code/simp/Main.cc:149`, `solver/maxacdc/code/simp/Main.cc:438`, `solver/maxacdc/code/core/AcdcUse.cc:129`, `solver/maxacdc/code/core/AcdcTrace.cc:222`, `solver/maxacdc/code/core/Solver.cc:11876`.

**What / why:** the fork expands the upstream interrupt handler to SIGTERM and calls its own statistics, use-file writer, and trace closer from that handler. These paths use `printf`/`fopen`/`fprintf`, grow strings, run compression, and read mutable vectors and clause references. A signal can arrive during an allocation or relocation. For example, `useReloc()` updates references before the old arena is replaced, while `useWrite()` dereferences those references through `ca`. A timeout at that point need not see a consistent snapshot. This matters because timeout output is part of the experiment data, not merely a diagnostic convenience. Standard I/O is not generally async-signal-safe; see the [signal-safety manual](https://man7.org/linux/man-pages/man7/signal-safety.7.html).

**Suggested change:** make the handler set a `volatile sig_atomic_t` request flag, then poll and stop at safe points in initialization, preprocessing, and search. Serialize statistics and close files in normal control flow. Keep a hard external kill deadline for failure to respond. Retain the existing immediate flush of improving `o` lines in normal execution.

**Evidence:** Inspected the call graph and relocation ordering. No signal-timing crash was induced; the failure probability is unmeasured. The unsafe pattern partially predates the fork, but the new traversal/writers and SIGTERM coverage are in scope. **Effort:** medium.

### Q3.3 — Medium: make the legacy temporary-clause ownership contract explicit

**Where:** `solver/maxacdc/code/core/Solver.h:683`, `solver/maxacdc/code/core/Solver.h:700`, `solver/maxacdc/code/core/Solver.cc:2886`, `solver/maxacdc/code/core/Solver.cc:9299`, `solver/maxacdc/code/core/Solver.cc:11641`.

**What / why:** legacy reasons are ordinary allocator objects that are deliberately absent from clause lists and watches, identified by `lastPoint == 0`, and freed through variable/level bookkeeping. Correctness depends on coordinated behavior in backtracking, conflict handling, strengthening, reset, and garbage collection. The comments explain this well, but the contract remains distributed and relies on a field otherwise owned by MaxCDCL. This is maintenance risk, not an observed lifetime bug.

**Suggested change:** centralize this protocol behind a small owner/helper with explicit operations for filing a reason, consuming a conflict, backtracking, and relocation. Document the sentinel in the clause abstraction and assert that ordinary clauses cannot acquire it. Preserve the arena and compact representation; do not replace every clause with a separately allocated smart pointer. Add targeted lifecycle checks when modifying these paths.

**Evidence:** Inspected hooks; the selected legacy regression configuration passed in both builds. **Effort:** medium. Lower priority than Q2.1 and Q3.2, especially if the legacy modes are retired.

### Q3.4 — Medium: work counters are search controls, with an inherited scan-count inconsistency

**Where:** `solver/maxacdc/code/core/Solver.cc:5856`, `:5857`, `:8724`, `:8731`, `:8742`, `:8748`; contrasting ordinary/simplified updates at `:525` and `:3545`; profiling interpretation at `solver/notes/results.md:1306`.

**What / why:** in the lookahead watch-replacement path, `c.setLastPoint(k + 1)` precedes `myTicks += k - c.lastPoint()`. That increment is always **-1**, regardless of the number of literals examined in that scan. This lookahead ordering is inherited from the supplied original solver. In contrast, ordinary and simplified propagation add the increment before updating `lastPoint`, which makes the lookahead inconsistency explicit. Other contributions are added to `myTicks`; this observation does not mean the whole propagation's counter is negative. It does mean these ticks are not an accurate independent count of literal examinations.

More importantly, `ticks + s_ticks + lk_ticks` controls phase allotments, a mid-phase elimination trigger, and the switch away from lookahead. It is not just a printed diagnostic. Encoded clauses and auxiliary propagations therefore influence scheduling even when a particular added clause never forces an original literal. This is one concrete mechanism to investigate when explaining the saved MANN observations (`solver/notes/results.md:1449`, `:1463`); I have **not** established it as their cause.

**Suggested change:** document these counters as inherited search-control metrics. For performance diagnosis, add a separate accurate scan/watch counter, or use externally measured instructions, while leaving scheduling ticks unchanged. If correcting the scheduling counter, capture the previous scan start before changing `lastPoint`, choose and test a consistent accounting convention, and make the behavioral change explicit under the project's switch/baseline policy. Do not bundle it silently into a supposedly search-preserving optimization or instrumentation patch.

**Evidence:** Inspected the direct arithmetic, its upstream counterpart, and all three scheduling uses. No benchmark, causal replay, or scheduling change was performed. This is included because the fork modifies these propagation paths, adds clauses traversed by them, and interprets the counters in its performance analysis; it is not a general review of upstream scheduling. **Effort:** small for documentation/separate counters; medium for a validated scheduling change and its experimental evaluation.

## 4. Simple optimization opportunities — expanded second pass

**Revised priority:** the first report overstated encoder-startup work as the highest-priority performance target. Existing evidence points to propagation and search behavior as the larger costs. In the archived `max_cut_60_500_6` step-7c profile, total CPU time is 67.82 s and the encoder reports 0.003 s: even eliminating that entire recorded encoder time would save only approximately **0.0044%** of that run (`solver/results/raw/c19_profile/max_cut_60_500_6.asc__7c__s2.out:545`, `:555`). The existing profiles attribute most of the extra time to lookahead propagation (`solver/notes/results.md:1304`, `:1328`). These are **older, ungated configurations**, not measurements of the current C20 command or of any proposed optimization. I read their saved outputs; I did not rerun the experiments or independently reproduce their timings. This distinction prevents a startup micro-optimization being presented as a solution to the observed search slowdowns.

The useful distinction is between (a) removing work while preserving the installed formula and search, and (b) installing a smaller encoding or changing compilation, which can change the search. Start with the small, checked cleanup in Q4.5. Investigate Q4.6 for a reduction that persists into search, and Q4.4 for whole-program compilation. Treat Q4.1/Q4.7/Q4.2/Q4.8 as cheap startup/maintenance improvements, and Q4.9/Q4.3 as memory improvements. Original finding identifiers are retained below; the order reflects this revised priority.

No benchmarks were run. Structural savings below are not speedup claims. For an initialization fraction `f` and initialization speedup `s`, total speedup is `1 / (1 - f + f/s)`; the example above illustrates why measuring `f` matters.

### Q4.5 — Small, directly checked: eliminate inactive and duplicate legacy lookahead cleanup

**Where:** `solver/maxacdc/code/core/Solver.cc:6467`, `:6654`, `:6695`, `:6737`, `:9851`, `:9861`.

**What / why:** ordinary MaxCDCL lookahead calls the fork's `lkReset()` after contradictions even when the legacy ACDC lookahead feature is disabled. `lkReset()` has no inactive guard: it assigns `lkCnt = lkBase`, calls `lkFlush()`, and processes the reason container. This occurs both with no ACDC flags and with the current encoder configuration. When the legacy feature is enabled, the explicit `lkEnd()` before `furtherLookahead()` is followed by the `LkGuard` destructor's second `lkEnd()`. Because `lkActive` remains true, the second end repeats the reset and copies the counter vector after the first end has already set `lkInCall = false`.

This is not merely source-level speculation about an optimizing compiler. In the temporary standard `-O3` binary, disassembly retains calls to `lkReset()` and its vector-assignment machinery. Temporary call counters over the 34 regressions found **457 inactive resets** with no flags, **112 inactive resets** with the current C20 command, and **69 second end calls** in the legacy configuration. These are totals over small checks, not estimates of a production call rate.

**Suggested change:** guard inactive resets, preferably at the call sites if the goal also includes removing call overhead; make the end cleanup conditional on `lkInCall`, retaining the end-of-call invariant assertions. Preserve reset behavior after a real contradiction and before further lookahead. Do not delete the RAII guard: it covers early returns. A narrow guard is preferable to duplicating the entire propagation loop for every optional feature.

**Estimated gain / measurement:** remove all demonstrated inactive reset work, and one extra `lkCnt` copy per demonstrated second end. The inactive vectors are empty, so that saving is small; an active duplicate costs work proportional to the counter vector. No credible percentage of total runtime follows from the counts. Measure call counts and instructions in the affected functions, then whole-run instructions and search-counter equality. The archived profiles do not establish this as a major bottleneck.

**Evidence:** Checked source, optimized machine code, instrumented call counts, and a temporary C++ prototype with an early inactive return and conditional end reset. **102 original/prototype comparisons** (34 inputs × 3 configurations; 204 solver executions) agreed on objectives, validated models, output answers, principal search counters, and non-timing ACDC statistics. This is limited regression evidence, not equivalence for every lifecycle. **Effort:** small. No repository implementation was changed.

### Q4.6 — Medium, potentially more useful than startup tuning: omit impossible sequential-counter cells

**Where:** `solver/maxacdc/code/core/Solver.cc:11143`, `:11418`, `:11453`, `:11466`.

**What / why:** the sequential encoding allocates a rectangle of `(n - 1) * k` auxiliary cells. For a prefix containing `i + 1` inputs, counts `j > i + 1` are impossible. The first row explicitly fixes its impossible cells false; later rows still allocate those cells and emit implications involving them. A triangular layout can represent those cells as false constants and simplify the associated clauses before allocation.

**Suggested change:** allocate only `j <= min(k, i + 1)`, omit clauses made tautological by impossible cells, and omit overflow clauses whose counter antecedent is impossible. Keep the escape/preference guard on the actual overflow clauses. Update **both** the selector's cost and the emitter's cost, and preserve an independent extension-equivalence test. This is a standard simplification of this encoding, not a proposal to change the pruning theorem.

**Estimated gain / measurement:** before `encInline`, for `1 <= k < n`, this saves `k(k - 1)/2` auxiliaries and `k² - 1` clauses. For one guard literal, a structural example at `n = 32, k = 16` changes 496 auxiliaries / 1,007 clauses / 2,480 literal occurrences into 376 / 752 / 1,865. **That is not a representative production saving:** the current selector would choose another form in many such examples. Enumerating all unit-weight cases with `2 <= n <= 64` found 197 cases choosing the old sequential form, none with `k > 4`; the largest reduction in their raw clause-plus-auxiliary score was about **9.4%**, at `n = 13, k = 3` (117 to 106). Updated costs can also change the winning form: at `n = 8, k = 3`, the current totalizer score is 61; the triangular sequential score would be 56, versus 67 for the old sequential form.

The existing saved hard-instance outputs under the current rule contain sequential encodings (321 selected constraints across the 181 outputs in `solver/results/raw/c20_sample_d5b1low/`, read only). Thus this is a reachable opportunity, but the counts do not predict a gain. Existing auxiliary inlining and subsequent preprocessing may remove some of the same structure already. Compare **post-inlining and post-preprocessing** clauses, auxiliaries, literal occurrences, binary/long watches, lookahead propagations, completion decisions, conflicts, instructions, and solve results. Fewer clauses do not guarantee faster search; budget selection and clause ordering can also change.

**Evidence:** Checked an isolated prototype of both old and triangular clause-generation patterns against the repository's independent extension checker: **6,152 input-and-guard assignments**, all `2 <= n <= 8`, all `1 <= k < n`, matched `guard OR popcount(inputs) <= k` for both encodings. Counts above were generated, not guessed. The production emitter, its inliner, and auxiliary model completion were **not** changed to this layout or validated together. **Effort:** medium for implementation, cost integration, and meaningful solver checks. A performance experiment is needed before enabling it by default.

### Q4.4 — Whole-program opportunity, gain unmeasured: reproducible LTO/PGO experiments

**Where:** `solver/maxacdc/code/mtl/template.mk:50`, `:100`, `:110`, `:133`; validation controls at `solver/maxacdc/code/simp/Main.cc:597`.

**What / why:** ordinary `make` already uses `-O3`, with debugging information and assertions. `make r` also uses `-O3`, but defines `NDEBUG`, removing assertions and the final original-input model check. There is no missing basic optimization level to enable. The fresh release executable already dynamically links system zlib, libc++, and libSystem. The search is built from the project's own sources; switching zlib between static and dynamic linkage has no demonstrated benefit for its hot loops.

**Suggested change:** after dependency tracking and release model validation are reliable, test LTO with matching compilation and linking flags; then consider PGO trained on a separate subset and evaluated on held-out families. Cross-translation-unit optimization may help calls into `Acdc*.cc`, but optional hooks already have guards and the principal propagation code is in one translation unit, so do not assume a dramatic LTO gain. A host-specific CPU target is an additional experiment only for binaries restricted to compatible machines. Record compiler, flags, source state, and binary hash, with separate object directories for build variants. The [Clang user manual](https://clang.llvm.org/docs/UsersManual.html) documents the relevant options.

**Estimated gain / measurement:** unknown; `NDEBUG`, LTO, and PGO can improve or regress a particular workload. Compare independently validated solve results, solved counts, instructions, CPU time, peak RSS, and conflicts/decisions over fixed seeds. Treat changes in search counters separately from changes in cost per operation. Use held-out inputs for PGO and include both current ACDC settings and baseline. Static linking is primarily a deployment choice here; removing `-g` primarily reduces artifact size. There is no evidence in this review to justify a new container library, replacing the clause arena, adding SCIP, or changing the C++ language level solely for speed.

**Evidence:** Checked the standard/release commands, compiler identity, dynamic dependencies, and existing guarded hook structure. No LTO, PGO, alternative library, static build, or compiler-version comparison was run. **Effort:** small for an LTO variant; medium for a reliable PGO experiment. Potentially broader reach than encoder startup improvements, but less certain than the eliminated work in Q4.5.

### Q4.1 — Small startup improvement: gate before estimating, then reuse chosen costs

**Where:** `solver/maxacdc/code/core/Solver.cc:11191`, `:11140`, `:11415`.

**What / why:** at the reviewed commit the candidate loop calls `estimate(cs[i])` before computing the cheap delay and rejecting candidates over the gate. The estimator performs subset-count dynamic programming and a totalizer traversal. Retained counting constraints repeat those calculations during emission. With a delay gate but no budget, size estimates do not decide which constraints survive: the final `kept` list is reconstructed in original index order.

**Suggested change:** compute delay first; estimate only surviving candidates and only when the selection needs costs. For the current budgeted mode, retain normalized weights, costs, and the selected form for accepted candidates. Preserve the sort keys, tie-breaking, selected-constraint order, and emitted-clause order. Do not move the gate before unit-producing simplification rounds: those deliberately change the reduced formula. Combine the cached plan with Q1.2 instead of adding a third implementation of the estimator.

**Estimated gain / measurement:** removes all estimator work for gated-out candidates and one duplicate cost-analysis pass for retained counting constraints. A selected totalizer currently has two counting traversals plus its emitting traversal; caching removes one counting traversal. This applies only where the gate actually operates: the current command disables it on formulas without hard clauses. Measure estimator calls, map allocations, traversal visits, `encTime`, and total time; compare selected constraints and dumped clauses exactly. The archived encoder-time example above bounds the practical benefit on that run.

**Evidence:** Inspected deterministic control flow; no current-workload timing measured. The uncommitted working-tree change already moves the estimate after the gate. It does **not** implement cached plans or the unit-weight fast paths below. **Effort:** small for gate ordering; medium for cached plans. This supersedes the first report's “highest priority” performance label.

### Q4.7 — Small to medium startup improvement: use exact arithmetic costs for unit weights

**Where:** `solver/maxacdc/code/core/Solver.cc:10793`, `:10815`, `:11132`, `:11140`, `:11401`, `:11415`.

**What / why:** even when every weight becomes one after gcd normalization, the plain-cost routine allocates a dynamic-programming array and the totalizer-cost routine builds maps and enumerates pairs of child sums. Unit-weight costs have much cheaper exact computations. This matters for selection, where many candidate encodings are counted but never emitted.

**Suggested change:** for unit weights, compute the plain count as the capped binomial coefficient `C(n, b + 1)`, preserving the `PLAIN_CAP + 1` saturation and handling multiplication without overflow. For the unit-weight totalizer, child reachable values are the contiguous intervals `1..min(child_size, K)`, with `K = b + 1`. At each non-root internal node the number of emitted clauses is `(a + 1)(c + 1) - 1`; its output count is `min(a + c, K)`. At the root count only pairs with sum at least `K`, using a bounded triangular-sum formula. Preserve the current binary split and account separately for the final guard clause. Traverse the tree arithmetically without constructing its maps. Keep the generic weighted path.

There are cheaper boundary cases too: for `b = 0` and positive weights, the plain form consists of exactly `n` singleton covers; one term with a non-vacuous bound likewise needs one guarded clause. Select those directly where the current cost/tie rules permit it. Do not replace a general weighted count with a unit formula merely because the original Max-SAT input has unit soft weights: the derived terms can have larger weights.

**Estimated gain / measurement:** unit plain counting changes from `O(n*b)` work and `O(b)` storage to at most `O(min(b+1, n-b-1))` binomial steps, often stopping early at the cap. Unit totalizer counting can use `O(n)` arithmetic tree nodes with no map nodes or cross-products. For `n = 64, b = 31`, the original traversal visits 2,463 child pairs across 127 tree nodes; arithmetic node counts return the same 1,874 clauses including the guard, and 321 auxiliaries. This is a reduction in **cost calculation**, not a removal of the actual encoding's clauses or propagation work. Combine it with caching rather than adding their isolated savings as if independent. Measure cost-call counts, allocations, and startup time, with byte-identical selected forms and clauses.

**Evidence:** Checked 2,016 cases (`2 <= n <= 64`, `1 <= b < n`): compiled copies of the actual commit's `encPlainCount` and `encGteNode` agreed with the capped binomial and arithmetic tree formulas. This tests finite-domain counts; the arithmetic implementation still needs overflow-safe production code. The generic weighted emitter was not changed. **Effort:** small for binomial/boundary fast paths, medium for shared arithmetic totalizer costs. Keep the plain-on-tie and strict sequential-vs-totalizer tie rules.

### Q4.2 — Small to medium startup/memory improvement: remove tree allocations and deep copies

**Where:** `solver/maxacdc/code/core/Solver.cc:10960`, `:11075`, `:11214`, `:11441`; reusable-weight precedent at `:9635`.

**What / why:** each candidate builds a node-based `std::map<int,int>` for literal weights, then is deep-copied into `cs`; selected candidates are deep-copied into `kept`. Plain covers are materialized as vectors of vectors before they are copied to the clause buffer. These costs can be removed with standard containers and ownership changes.

**Suggested change:** reuse a dense weight array with a touched-index list, as the legacy `pcInit()` already does; sort touched indices before emission to preserve map order. Move completed candidates into `cs` and selected candidates into `kept` once their old values are no longer used. Reserve known bounds. Emit plain covers through a callback directly into the existing clause buffer. For general weighted totalizers, consider sorted vectors in place of maps only after profiling; their duplicate handling and iteration order must remain correct.

**Estimated gain / measurement:** a reusable dense array costs about `8*n` bytes for `2*n` 32-bit literal weights; it avoids one tree allocation per distinct weight entry. It may be a poor memory trade for huge sparse domains, so keep the sparse option in view. Moves avoid two copies of selected candidates' nested buffers. Streaming avoids storage proportional to the sum of lengths of all materialized covers. No runtime percentage is known. Measure allocations, peak initialization memory, and `encTime`, and compare clause dumps plus extension-equivalence checks.

**Evidence:** Inspected containers, lifetimes, and ordering. No production replacement or workload measurement. **Effort:** small for moves/reserves, medium for the reusable array and streaming callback.

### Q4.8 — Small startup improvement: avoid normalizing already normalized clauses a second time

**Where:** `solver/maxacdc/code/core/Solver.cc:10643`, `:10669`, `:10692`, `:10732`.

**What / why:** `encAddClause()` sorts and removes duplicates/tautologies before buffering. `encInline()` also sorts its resolvents, which are formed as duplicate-free, non-tautological unions. `encFlush()` maps surviving virtual auxiliary IDs to real IDs in increasing order and calls `encAddClause()` again, which repeats the sort and scan. The monotonic renumbering preserves ordering and signs; original variables remain below the auxiliary range.

**Suggested change:** split normalization/buffering from installation, with an explicit contract for an already normalized nonempty clause. Keep a generic normalization entry point for other callers and debug assertions at the normalized installation boundary. Do not remove the first normalization or the resolvent sort.

**Estimated gain / measurement:** removes one final sort and deduplication/tautology scan per installed buffered clause, roughly `sum O(L log L)` sorting work over clause lengths. Most clauses are short and their sorts are cheap; this is not a major search optimization. Measure sort calls/comparisons and initialization time, checking identical clause dumps and ordering.

**Evidence:** Inspected all buffer append paths and monotonic remapping. Added strict-order/no-complement assertions immediately before the flush's call in the temporary prototype; they passed the regression comparisons in Q4.5. The second sort itself was not removed, and this was not an exhaustive test of every encoder option. **Effort:** small, provided the normalized-clause contract is explicit.

### Q4.9 — Small memory improvement: release construction state and skip disabled profiling metadata

**Where:** `solver/maxacdc/code/core/Solver.cc:10507`, `:10527`, `:10631`, `:10695`, `:10742`, `:10765`, `:11361`, `:11429`, `:11562`; consumer `solver/maxacdc/code/core/AcdcUse.cc:147`.

**What / why:** `encFlush()` releases its main clause buffers, but `encVirtRole`, `encVirtKind`, and `encVirtGone` remain members with allocated storage after their construction role ends. `encPendingUnits` also remains after its units have been copied and propagated. Constraint records (`encCons`) and per-buffer-clause ownership (`encBufOwner` and resolvent owners) are populated even with `useOn == false`, although their observation consumers are guarded by `useOn`.

**Suggested change:** free the three virtual-auxiliary arrays after flushing, and pending units after initialization has consumed them. Condition optional constraint and owner metadata on `useOn`, adapting all owner lookups/resolvent paths together. Preserve constraint indexes when profiling is on, aggregate counters, and the separate **real** auxiliary polarity array `encAuxNeg`, which is required for model completion during search. Avoid a blanket clear of all encoder state.

**Estimated gain / measurement:** release payload of roughly `3*Avirtual` bytes plus pending-unit storage from the persistent solver; optional metadata can avoid about `24*C` bytes of constraint records and `4*B` bytes of buffered owners (measured 24-byte `EncCon`), plus capacity and temporary-owner overhead. These are container payloads, not guaranteed RSS reductions: allocator retention and peak overlap matter. Test identical search/results with profiling off, and unchanged ownership/counter files with profiling on; record capacities and peak/live allocated bytes.

**Evidence:** Inspected producers/consumers and object sizes; no production patch or allocator/RSS measurement. **Effort:** small for releasing dead construction arrays, small to medium for conditional metadata.

### Q4.3 — Medium for instrumented runs: account for and reduce profiling memory

**Where:** `solver/maxacdc/code/core/AcdcUse.cc:24`, `:36`, `solver/maxacdc/code/core/Solver.h:939`, `solver/maxacdc/code/core/AcdcSample.cc:37`, `:345`, `solver/maxacdc/code/mtl/Alloc.h:44`.

**What / why:** `useIdOf` and `smpIdOf` index a dense `int` vector by `CRef`, an offset in 32-bit arena words, not by clause number. A tracked reference near the arena's high-water mark can require a mapping approximately as large in bytes as the used arena, even with few tracked clauses. `useClauses` also copies each clause and retains all per-clause counters. `sizeof(UseClause)` is 120 bytes on this build, before literals and spare capacity.

The sample's memory cap is an estimate, not a strict allocation cap: its `12 + 16` header/watch estimate differs from the measured 16-byte clause header before extra fields and omits the dense map and other container capacities. Reported sample bytes should not be interpreted as actual added RSS.

**Suggested change:** report container sizes/capacities as well as logical clause bytes. Evaluate sparse or paged CRef lookup for sparse tracking; dense lookup may remain faster when most clauses are tracked. Use actual allocator/header costs and either enforce full accounting or describe the cap as a target. Measure ordinary settings without `-acdc-use` as well as instrumented settings.

**Estimated gain / measurement:** a sparse alternative replaces `4*(max_CRef+1)` bytes with storage proportional to tracked clauses, at a lookup-cost tradeoff. A million `UseClause` records alone cost about 120 MB before literals/capacity. No workload RSS or speedup is claimed. Measure memory and instrumentation overhead separately from changed search behavior.

**Evidence:** Checked compiled object sizes; inspected indexing and accounting. **Effort:** small for accounting, medium for representation changes. This finding concerns optional instrumentation/sample modes, not the current C20 command with those features off.

## Validation performed

### First pass, retained evidence

- Confirmed the target commit and working-tree status; compared the tracked fork against the supplied original tree with normalized line endings.
- Built clean temporary copies with `make -j2` and `make r -j2`, Apple Clang 21.0.0, arm64 macOS, without SCIP. The standard build had no warnings. The release build had 11 unused/set-but-unused-variable warnings in inherited code; these were not treated as new fork findings.
- Replayed all 34 saved MaxACDC regression inputs through the copied exactness harness with four configurations, once per build: no switches; `-acdc-encode`; the exact current C20 command from the brief; and `-acdc-fixed -acdc-lookahead -acdc-rename-map -acdc-lookahead-check=1`. All **272 checks** passed, including brute-force objective and printed-model validation. Each solver subprocess had a two-second limit; the two batches took approximately 2.3 and 1.3 seconds. These are correctness-check durations, not comparative timing results.
- Separately reproduced the known budget-0.5 failure and the no-switch hard-clause reproducer described in Q3.1. The latter used the copied fork executable, not an independently built original executable.
- Ran 15 small encoder-extension cases using the copied `c18_encode_test.py`: 12 were checked and 3 were classified `gone`, with **5,869 assignments** checked. Exercised plain encodings, long-hard-clause shared chains, and term auxiliaries. This small sample did **not** exercise sequential or totalizer emission.
- Ran the copied `test_fuzz.py` unit suite: **8 tests passed**. Used Python 3.14.3. Did not execute experiment runners or the full tooling suite.
- Demonstrated missing core-header rebuilds with a make dry run, silent orphan options with a tiny temporary formula, and the cross-seed checker defect with synthetic rows.
- Compiled size probes: `Clause` 16 bytes in both trees; `Solver` 3,488 bytes original versus 6,248 bytes fork; `UseClause` 120 bytes, `EncCon` 24 bytes, `SmpEntry` 32 bytes, `SmpStored` 48 bytes. These are object sizes, not total memory usage. The approximately 2.7 KB extra fixed solver state is not itself a meaningful optimization target.

### Second pass, additional evidence

- Rebuilt the exact commit's standard `-O3` executable in the second temporary tree; the checked prototype was derived from that copy, not from uncommitted repository fixes.
- Read existing C19 profiles and saved C20 outputs, including their reported encoder times and selected encoding forms. This was a read-only examination of prior evidence, not a fresh performance evaluation. The older ungated profiles and the current-rule saved output set are distinguished in Q4.
- Checked optimized arm64 disassembly to verify that inactive legacy reset work survives compilation. A temporary counters-only build ran 34 regressions × three configurations (102 runs), validating costs and models against brute force. It recorded the inactive-reset and duplicate-end counts in Q4.5.
- Compared the exact-commit executable with the temporary cleanup-guard prototype on the same 102 input/configuration pairs (204 executions). All pairs passed original-input model/objective checks and matched answer lines, main restarts/conflicts/decisions/propagations, and non-timing ACDC JSON statistics. The prototype retained existing assertions and added the normalized-buffer assertions described in Q4.8. No timings were compared.
- Compiled the commit's actual plain/totalizer cost functions into a standalone small checker. The 2,016 unit-weight cases matched arithmetic alternatives, including the plain-count cap. Separately enumerated the current form selector to distinguish large theoretical sequential-counter reductions from cases where that form is actually selected.
- Exhaustively compared the old and triangular isolated sequential encodings against `guard OR popcount <= bound` over 6,152 input/guard assignments, using the repository's DPLL extension checker. This is 6,152 assignments checked against **each** encoding, not 6,152 solver benchmark runs. The production triangular emitter and completion/inlining integration remain unimplemented and untested.
- Inspected metadata lifetimes, all encoder buffer-append paths, final renumbering order, and scheduling-counter consumers. These checks support proposed changes, not a claim that the unimplemented changes already work in production.

## Not covered

- No benchmarks, large-instance runs, or current experiment reruns. Archived profiles/output values were read and used to bound/prioritize opportunities, but their timings and experimental conclusions were not independently reproduced. Proposed runtime gains have not been measured.
- No full 35-configuration fuzz campaign, exhaustive option-interaction testing, sanitizer build, or forced-GC/backtracking stress campaign. Signal-handler timing failures were assessed statically.
- No independent proof of the pruning lemmas, complete proof-logging audit, or guarantee of exactness for every input. First-pass whole-encoder extension tests did not cover sequential/totalizer emission; second-pass isolated counter/count checks do not fill every production-integration gap.
- No root-cause repair of the documented upstream invalid-model defect, and no fresh original-MaxCDCL executable comparison. Original-source comparison and original/fork header-size probes were performed.
- No SCIP, MAXHS, or local-search optional build, Linux/static build, other compiler/architecture, or repeated-solve/library-embedding lifecycle review.
- Python review was secondary: concentrated on the harness/checker, general runner, and current C19/C20 execution/resume paths. Historical analysis scripts and mathematical/statistical conclusions were not comprehensively audited.
- MaxCDCL's unchanged algorithms, formatting, and historical commented-out code were not reviewed as general cleanup targets. Findings about inherited build/checking behavior are included only where the brief explicitly asks about the whole build or the fork's integration.
- No certification of the newer uncommitted implementation fixes, and no integration of the optimization prototypes into repository code. In particular, no post-inlining speed or size improvement is established for the triangular counter.
