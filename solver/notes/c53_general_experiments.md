# C53 preprocessing experiments across families, 28 November 2026

The comparison starts at MaxACDC commit `592aff0`. Performance measurements below were taken with the optimization builds, before the two independent correctness repairs described below. Two implementation changes preserve C53's deductions and the observed search. In the first timing panel they saved about 3% of aggregate preprocessing CPU. A separate change to the subsumption queue recovers a missed unit and gave the largest improvement at low cost. Immediate repeats of vivification gave smaller formulas than full confirmation on all three applications where the old stopping rule missed reductions. On program-disambiguation the queue correction alone removed more occurrences than either vivification schedule. A stronger residual also gave a slower proof on the search-heavy maximum-common-subgraph instance.

## Primary circuit-debugging instance

The primary input is `a2bc02ec50e92e85b7218f2afe7fd2b7.wcnf.xz` (772,183 variables and 2,223,029 soft clauses). The following runs use release `65b978890dd1`, its default random seed, one solver process at a time and the same encoder settings as the eight-instance panel. Elapsed time excludes decompressing the input and the independent model check. Both completed configurations proved optimum 1 and the returned assignments checked against the original input.

| Mode | Preprocessing CPU (s) | Search CPU (s) | Elapsed (s) | Conflicts |
|---|---:|---:|---:|---:|
| Ordinary MaxACDC | 8.38 | 29.91 | 39.01 | 966 |
| C53 with early clauses, encoder clauses left unshortened and long escape tests disabled in subsequent encoder passes (`p0o`) | 59.96 | 21.72 | 83.05 | 384 |
| C53 with early clauses, unrestricted (`p0`) | ≥600, unfinished | Did not start | 612.27 at timeout | — |

The initial encoder fixed 23,915 of the 772,183 input variables. For the remaining 748,268 variables its separate clause budgets retained 457,477 strict and 477,934 non-strict counting constraints. One variable can contribute to both counts. On the same earlier release (`8101f86c3c86`), the matched three-seed comparisons took 75.35–82.71 elapsed seconds with plain MaxCDCL and 41.95–43.61 seconds with ordinary MaxACDC. Enabling the constraints gave a 1.78–1.91× total speedup by seed. Both modes proved optimum 1 on every seed. Ordinary MaxACDC uses these constraints too, so its comparison with C53 measures the additional effect of the preprocessing schedule.

In the C53 variant shown, the formula entering search fell from 12,507,959 to 5,575,528 clauses and from 35,823,244 to 14,922,209 literal occurrences. Its 8.19-second search saving came with 51.58 more CPU seconds of preprocessing. At the observed search cost of 21.72 seconds, this mode would have to preprocess in 16.57 CPU seconds to match ordinary MaxACDC’s total of 38.29 CPU seconds. The first elimination pass alone took 21.96 seconds. The unrestricted early-placement C53 run reached its 600-CPU-second limit during preprocessing (604.70 user CPU seconds, 612.27 elapsed seconds at exit). Its last completed stage reread 6,417,208 clauses, and its next encoder pass began at 84.3 CPU seconds. It never entered search. The [method comparison](../results/c53_circuit_methods.csv) includes the archived default-seed comparisons and the repaired release, with status, build hash and flags for each row. The [recorded runs and model checks](../results/raw/c53_circuit_release_20261128_121810_248194/runs.csv) give the individual timings.

### Why ordinary MaxACDC gains on this input

The gain predates the two correctness repairs. On the older default-seed run, ordinary MaxACDC used exactly the same 966 conflicts, 24,804 decisions and 19,470,248 propagations as the repaired build. Both solvers ruled out cost 0 before the first conflict. Once a cost-1 model appeared, they had matching bounds and needed no additional conflicts.

A separate [three-way comparison on the repaired release](../results/c53_circuit_units.csv) tested whether the encoder’s initial unit deductions explain the gain. All three runs used the default seed and ran serially. Tiny positive clause budgets in the units-only control left the encoder’s 23,915 unit deductions intact. Its log confirms that it added zero non-unit clauses and zero auxiliary variables. Each mode proved optimum 1 and the returned model was checked against the original input.

| Mode | Variables eliminated before search | Time in elimination (CPU s) | Preprocessing (CPU s) | Search (CPU s) | Total (CPU s) |
|---|---:|---:|---:|---:|---:|
| Plain MaxCDCL | 224,194 | 24.83 | 26.42 | 44.24 | 70.66 |
| Encoder units only | 226,098 | 23.99 | 28.52 | 42.00 | 70.52 |
| Ordinary MaxACDC, units and clauses | 33 | 1.87 | 8.64 | 31.04 | 39.68 |

The units-only result was within 0.15 CPU seconds of plain MaxCDCL. Adding the non-unit clauses altered which variable eliminations qualified and substantially reduced time in that phase. The search also used fewer decisions. Both the modified residual formula and use of the retained clauses during search can contribute to that gain. In an earlier whole-run observer on the same instance, added clauses participated in 589 of 966 conflict analyses and accounted for 25.1% of forced original-literal propagations across search and lookahead. Those counts establish use of the clauses, without attributing a specific number of seconds to their direct propagation.

## Railway-timetabling on the repaired release

The railway loss in the earlier comparison was on `SingleDay_2_weighted`, input `085bf43f01b852422f2804e3cfadc3e5`. The repaired release `65b978890dd1` ran plain MaxCDCL and ordinary MaxACDC on three matched seeds. All six proved optimum 6,150. Their returned assignments passed an independent check against the original input. Ordinary MaxACDC used its usual encoder flags with search observation disabled. The six processes ran concurrently on the same machine and read an already decompressed input.

| Seed | Plain MaxCDCL, user CPU s | Ordinary MaxACDC, user CPU s | MaxACDC / MaxCDCL |
|---|---:|---:|---:|
| Default | 796.28 | 2,319.01 | 2.91× |
| 1 | 1,434.48 | 2,247.26 | 1.57× |
| 2 | 1,281.68 | 1,225.54 | 0.96× |
| Geometric mean | 1,135.48 | 1,855.36 | 1.63× |

The earlier ratios were 2.97× on the default seed and 1.66× across all three. Each repaired run reproduced its archived sequence of incumbent costs and conflict counts at each improvement, plus the same final totals for conflicts, decisions and propagations.

Default-seed preprocessing took 0.303 user CPU seconds for MaxCDCL and 0.338 for MaxACDC. It left 13,959 and 26,153 clauses respectively. MaxCDCL found cost 6,150 after 106.0 elapsed seconds and proved it in another 693.6. MaxACDC found it after 138.4 elapsed seconds and proved it in another 2,185.8. The proof after the first optimal solution took 763,837 conflicts with MaxCDCL and 2,182,945 with MaxACDC. Seed 1 shows the same distinction particularly clearly. MaxACDC found cost 6,150 first (95.6 vs 108.7 elapsed seconds) and completed its proof later.

The C53 configuration used in the circuit-debugging comparison (`p0o`) also ran on the default seed. It preprocessed in 0.568 user CPU seconds, reported cost 6,150 at conflict 758,081 and reached its 1,800-second CPU limit before proving optimality. It used 1,797.4 user CPU seconds and 2.9 system CPU seconds. This gives a lower bound on its time to prove the optimum. The three-seed comparison covers plain and ordinary only. [Per-run results and exact switches](../results/c53_railway_release.csv)

The [follow-up railway analysis](railway_timetabling.md) identifies the emitted clauses, measures how they change proof search, and tests an exact graph reduction that brings both solvers below one second end to end on this instance.

## Builds and measurements

The eight-instance panel covers a generated 4-regular Max-Cut graph and seven MaxSAT application families. The five-instance panel uses different application families selected from previous ordinary MaxACDC timings (5–30 CPU seconds), independently of how C53 performs. A third panel selects three further families on search-dominated ordinary MaxCDCL runs. Each family contributes one instance, for 16 distinct benchmark instances in total. All inputs are unweighted partial MaxSAT or MaxSAT. The application results use the normal encoder flags, early placement of our constraints (`-acdc-prep-clauses=0`), and all four C53 procedures including long escape tests. Early placement is an explicit experimental choice. The C53 switch alone selects placement 2, which initially holds back the encoder’s non-unit clauses. Ordinary MaxACDC in the second panel has the same encoder configuration with the C53 loop disabled.

Times are child user CPU seconds on one arm64 Mac. Search is total user CPU minus the solver's time at search entry, so it includes final reporting. We report the incurred cost of timeouts and leave unobserved phase timings empty. Some other studies ran concurrently. The speed comparison alternated the order within pairs, ran one solver at a time and disabled the optional identity observer. The timings support workload-level comparisons, especially for large differences. Each completed benchmark model was checked against its original input. The longer second-panel runs also matched the independently recorded optimum.

## Keeping existing deductions and search

The encoder used to index occurrences for every free literal, although it queries only free objective variables with a non-unit definition. It now indexes both signs of each eligible variable, in the same clause order, including occurrences outside candidate definitions. The loop also carries the fingerprint computed by the last procedure into the next round. A new loop invocation still reads the formula afresh, including after constraints are released.

Across eight cases, two seeds and two modes (preprocessing only and full solve), all 32 matched pairs agreed on every recorded non-timing step and on an independent ordered digest at search entry. All 14 pairs in which both solves completed agreed on the optimum, conflicts, decisions and propagations. The two remaining solve pairs on the generated graph reached the 20-second limit in at least one arm. The observer covers live clause and literal order, root trail, elimination and reconstruction information, equivalence representatives and objective state. It does not measure every internal heap or watch list. A separate differential check of the encoder reader matched the frozen implementation in 30,000 generated states, including 5,209 recognized definitions. After both correctness repairs, a second comparison against frozen main used the default seed and a 40-second allowance. All 16 preprocessing/solve pairs on the same eight instances matched the non-timing steps and ordered search-entry digest. All eight solves finished in both arms and matched on conflicts, decisions, propagations and checked objective. Two audit-enabled regressions against the pre-repair audit build also matched, in both modes.

Four preprocessing repeats per instance gave a ratio of 0.970 for summed candidate versus reference CPU and 0.989 for the geometric mean of per-instance median ratios. The principal saving was on program-disambiguation. This is a modest speed improvement.

## Reductions after the loop would normally stop

The optional `-acdc-prep-audit` switch forces a round of the enabled procedures at the ordinary stopping point. Any change resumes scheduling and the next stop is checked again. Single-pass and disabled-procedure settings retain their existing limits. A no-change confirmation describes these procedures, their order and the solver's fingerprint. It cannot establish that no other scheduling order produces a smaller formula.

| Instance | Clauses, usual → confirmed | Literal occurrences, usual → confirmed | Preprocessing, usual → confirmed (s) | Default-seed search conflicts, usual → confirmed |
|---|---:|---:|---:|---:|
| program-disambiguation | 48,847 → 48,831 | 199,813 → 199,607 | 11.75 → 23.26 | 6,857 → 4,052 |
| tpr | 36,675 → 36,644 | 146,238 → 145,976 | 7.26 → 18.98 | 858 → 1,424 |
| oblique-decision-trees | 15,794 → 15,782 | 63,674 → 63,394 | 2.39 → 6.46 | 195 → 232 |

All 56 productive confirmation rounds on these three inputs changed the formula during vivification. Other procedures could act in the ordinary rounds that followed. The five other inputs had no productive confirmation. The direction of the conflict changes in the table was the same on the second seed.

On 2,000 distinct generated inputs (general partial MaxSAT and Max-2-SAT, 16 variables or fewer) we ran the audit with each of the three clause placements. All 6,000 answers and returned models passed brute-force checks. Of 1,965 inputs that reached confirmation, 245 gained another reduction in at least one placement. Elimination, encoder units and probing could also be productive in this sample. A four-variable, eight-soft-clause witness leaves six clauses, 14 occurrences and three soft literals with ordinary C53. Confirmation removes all of them, fixes three more variables and preserves optimum 2.

## Three changes to the order or amount of work

1. **Preserve the first pending subsumption item.** Queue compaction after processing its original entries discarded the first newly queued clause. In the three-hard-clause regression, subsumption shortens the middle clause to $(b ∨ c)$. Retaining it lets the solver derive the root unit $c$. Only program-disambiguation changed its ordered residual on the eight-instance panel. It fell from 48,847 to 48,357 clauses, from 199,813 to 198,342 occurrences and from 29 to 24 rounds. Conflicts fell from 6,857 to 2,549 on both seeds. Total CPU was 15.17 → 13.17 seconds on the default seed and 12.50 → 12.77 on seed 2. This correction is the first candidate for adoption. It is supplied as a C53-only patch because it changes the formula sent to search. On the same queue-fixed build, enabling full confirmation removed another 48 clauses and 456 occurrences, leaving 48,309 clauses and 197,886 occurrences, the smallest residual measured on this input. Eleven confirmation rounds found further vivification changes. Preprocessing grew from 10.29 to 16.74 seconds, while search grew from 2,549 to 4,619 conflicts (0.094 → 0.121 seconds). Both models attain optimum 0. The reductions from the queue and confirmation therefore combine, but the shortest proof among these two modes uses the queue alone.
2. **Revisit a rule after its own productive pass.** Remembering the input on which each procedure last ran allows it to run again after it changes the formula. On 393 generated cases that reached search, a final confirmation was productive on 23 under usual scheduling and on one under this variant. It used 2,355 procedure calls versus 4,809 with full confirmation (2,083 under usual scheduling). Six resulting size tuples differed from full confirmation. On tpr the variant left 146,090 occurrences, versus 145,976 with full confirmation. It does not replace the final check.
3. **Repeat vivification immediately while productive, then confirm.** This produced smaller residuals than ordinary scheduling plus confirmation on all three productive applications. Relative to the confirmed residuals above, it removed another 325, 110 and 65 occurrences respectively. In paired default-seed solves its effect was:

| Instance | Conflicts, confirmed → immediate repeats | Search CPU (s) | Total CPU (s) |
|---|---:|---:|---:|
| program-disambiguation | 4,052 → 1,823 | 0.157 → 0.028 | 25.63 → 32.24 |
| tpr | 1,424 → 668 | 1.197 → 0.578 | 18.94 → 16.24 |
| oblique-decision-trees | 232 → 144 | 0.020 → 0.017 | 6.25 → 7.76 |

The three optima were 0, 83 and 1. Immediate repeats improved search on all three, and improved total time on tpr against full confirmation. Usual C53 still had lower total time on tpr (10.44 seconds in the audit comparison). On AES a separate immediate-repeat run exhausted its 180-second CPU allowance in preprocessing. Its final residual is unknown.

## When a smaller formula pays for itself

On the independently selected panel, ordinary MaxACDC solved all ten instance–seed pairs. With a 60-second CPU allowance C53 reached search on none. The other three families besides those below were circuit-trace-compaction, close-solutions and discrete-event-system-diagnosis. Two default-seed runs continued in separate 240-second experiments.

| Instance | Literal occurrences, ordinary → C53 | Conflicts, ordinary → C53 | Preprocessing CPU (s) | Search CPU (s) | Total CPU (s) |
|---|---:|---:|---:|---:|---:|
| AES key recovery | 1,155,417 → 920,890 | 26,245 → 22,081 | 18.92 → 205.07 | 10.31 → 8.03 | 29.22 → 213.10 |
| ATCOSS | 826,550 → 608,736 | 10,015 → 4,731 | 12.32 → 147.90 | 1.81 → 0.77 | 14.12 → 148.67 |

On AES the first vivification removed 340,732 occurrences in 10.14 seconds. Repeated vivification cost another 146.4 seconds. Late passes still removed 8–26 occurrences each in roughly five seconds. On ATCOSS the initial encoder spent 99.89 seconds on escape tests (3.08 seconds with ordinary MaxACDC). These measurements identify different targets for reducing repeated work while preserving deductions. A family-specific rule or an absolute threshold for the last few removed literals would miss real work.

Three additional instances were chosen by ordinary MaxCDCL's historical timing, with 20–100 seconds total and less than 10% spent preprocessing. They give a direct test on problems whose reference runs spent most of their time in search. On maximum-common-subgraph, C53 and the queue correction both proved the checked optimum 34 with 199,885 conflicts and identical residual state. On access-control maintenance, both completed preprocessing with identical residuals and timed out in search under a 100-second allowance. Ordinary C53 spent 73.73 of 80.26 preprocessing seconds in two vivification passes. On SeanSafarpour both timed out in preprocessing.

Maximum-common-subgraph was selected for immediate repeated vivification using its historical ordinary preprocessing fraction, the lowest of the three. Immediate repeats plus confirmation removed 58 additional clauses and 129 occurrences relative to usual C53. Usual C53 proved 34 in 16.51 seconds preprocessing plus 35.41 seconds search. With immediate repeats, preprocessing took 41.92 seconds and search found cost 34, but the proof remained open after about 60 search seconds and 400,717 conflicts. Even allowing for the extra preprocessing, the smaller formula was slower to prove on this seed.

## Two attempts to make the expensive operations cheaper

- **Avoid detach/reattach for an unchanged vivified clause.** The prototype preserves propagation and recomputes the clause abstraction. On AES, all 28 vivification passes did the same number of simplification propagations and took 156.54 → 148.36 seconds. The final formula counts and all three search counters matched. Total preprocessing fell from 205.07 to 197.27 seconds in this single, non-interleaved comparison. On program-disambiguation, retaining watchers altered their order, left 1,011 more occurrences, and increased preprocessing from 14.61 to 15.72 seconds, although conflicts fell from 6,857 to 4,495. The prototype passed 400 small oracle checks. This is a scheduling experiment whenever watch order affects the next pass.
- **Reuse successful propagation between binary escape tests.** On a fixed set of hard clauses, a complete conflict-free closure from a singleton assumption also certifies that a singleton it implies has a conflict-free closure. Restricting reuse to the same round and complete probes skipped 892,418 of 1,427,414 binary escape tests on ATCOSS. The binary tests took 5.34 → 3.32 seconds and the full initial encoder 131.63 → 129.64 in the instrumented pair. Long escapes still dominate. On tpr, 9,091 of 18,850 tests were skipped but total wall time increased from 9.22 to 11.66 seconds. Emitted encodings matched on 125 small inputs and in separate dumps on tpr and program-disambiguation. Skipped propagations can change watch order and subsequent search. Both variants remain experimental.

## Hard infeasibility during preprocessing

A differential escape-test experiment found a wrong answer already present in frozen main. With early encoding a release build reported optimum 1 for a five-variable, six-hard-clause formula. In the hard part, setting variable 4 implies both 3 and 5 and violates the clause excluding their conjunction. Setting it false forces 1, then 2, then 4. The old encoder checked a level-zero unit contradiction and a hard propagation failure only through assertions. In release either failure could go unreported. This also affects ordinary early encoding outside C53. The repair sends hard contradictions from both encoder unit batches through initialization to the solver's UNSAT result. A soft cost bound hit has a distinct meaning and remains separate. The same [five-variable regression](../tests/data/c53_encoder_hard_unsat.wcnf) exercises both failure paths under different escape-test budgets.

An independent panel pairs 24 hard-infeasible and 24 hard-feasible inputs with four shapes of soft objective each. Across seven configurations, frozen main produced 105 false optima and 10 crashes on the hard-infeasible inputs. The repaired encoder passed all 768 hard-infeasible runs across eight configurations. A feasible control also exposed a separate defect in upstream MaxCDCL. Modern WCNF parsing initialized the solver’s exclusive upper bound to the sum of all soft weights. When the only feasible cost equals this sum, preprocessing can discard every feasible assignment. The same instance in legacy WCNF with a valid top value yields the right optimum on the upstream binary. The unweighted parser now uses sum + 1 for modern and top-less WCNF inputs, with a representability check. It continues to honor an explicit legacy top. The three-variable [boundary regression](../tests/data/c53_all_soft_violated.wcnf) has the unique feasible assignment `101`, which violates all three soft clauses and costs 3. Both final builds passed all 1,536 runs each (192 inputs × eight modes), including all feasible costs and assignments. The final release hash is `65b978890dd1`, and the debug hash is `f199953a7d24`. The [tracked independent oracle](../tools/analysis/c53_hard_oracle.py) regenerates the mixed feasible/infeasible corpus, and its [results](../results/c53_hard_oracle.csv) identify the builds and modes individually.

## Validation

On the final build the Python suite ran 131 tests, including the new reductions and wrong-answer regressions. Two existing tests for retired features were skipped. All six unweighted encoder checks passed, with 281,671 assignment checks. The final debug build passed 45,672 targeted regression and random-input runs across 11 modes, including all three clause placements under full confirmation. All 102 real-file gate cases passed their reference checks. The [independent hard-clause oracle](../results/c53_hard_oracle.csv) passed in all 3,072 final release and debug runs. All eight benchmark solves in the final identity comparison matched frozen main.

The broader gate also exercised C39's trial-probe mode, which cannot be combined with C53. On the pre-repair optimization build, each of the 26 unweighted gate failures was a 20-second timeout under this same C39 configuration. The other 29 configurations passed their draws. The same input and options triggered the probe child's pre-existing `Sinz.cc` assertion on pristine main in 25 cases. The remaining input solved correctly in standalone runs on both builds. These failures are recorded separately from the C53 checks. The diagnostic gate used the regular seeds, counts, configurations and deadlines. Failure shrinking was disabled after the initial run spent time reducing an already reproduced C39 timeout. The unchanged weighted solver passed its 64,320 fuzz comparisons and all eight encoder checks. The diagnostic run exported `PYTHONUNBUFFERED`, which made its subprocess buffering test fail. The final Python suite passed with normal buffering, as reported above. All 24 diagnostic stages finished. The 102 real-file comparisons also passed in this build. The [subprocess summary](../results/raw/c53_general_28/gate/subprocess-summary.csv) records every exit status and elapsed time.

## Which changes to use

The two bookkeeping improvements can run under the existing C53 settings. Use `-acdc-prep-audit` when testing the strongest residual obtained by a given rule order, or as an independent final check when developing a scheduler. I recommend adopting the queue correction first. It restores an omitted deduction at low cost and improved search on the measured instance where it changed the residual. For the most expensive procedure, the next experiment should prioritize clauses that recent shortenings or root assignments may have affected, then run a full confirmation pass in the usual clause order. A changed clause can affect propagation on clauses whose own text stayed the same. The final pass is what makes it possible to measure missed deductions. Compare both proof time and end-to-end time on search-dominated instances as well as the short-search cases.

## Reproduction and data

From the repository root, build frozen `592aff0` and the working tree in separate directories. Apply the optional identity instrumentation to disposable solver source copies with `solver/tools/analysis/c53_identity.py` and set `MAXACDC_PREP_IDENTITY=1` when running those binaries to record the independent digest. The paired runner takes two binary paths and creates a fresh directory with the flags, inputs, build hashes, logs and per-run and per-pair CSV files:

```sh
python3 -I solver/tools/analysis/c53_compare.py --ref /tmp/reference --candidate /tmp/candidate \
  --config p0 --mode both --seeds d,2 --cpu 20 --wall 65 --out /tmp/c53-paired
```

The [run-level CSV](../results/c53_general_runs.csv) contains 277 runs from 19 studies (16 benchmark inputs plus the audit witness). It identifies study, input, build, flags, limits and returned state. The first-panel paired solves, preprocessing timings and full confirmations are the `identity`, `speed`, `audit` and `audit_search` studies. The five-family comparison is `search_panel`, with its longer candidate runs under `search_diagnostic_240`. The three search-dominated cases are in `queue_search_panel` and `search_panel_viv`. The additional confirmation after correcting the queue is `queue_audit_interaction`. Regenerate the table with `python3 -I solver/tools/analysis/c53_compare.py collect solver/results/raw/c53_general_28 --out /tmp/c53_general_runs.csv`. Deltas below a millisecond are limited by the solver timer’s precision. The [audit oracle summary](../results/c53_audit_fuzz.csv) and [revisit oracle summary](../results/c53_revisit_fuzz.csv) count generated inputs separately from benchmark runs. The [audit regression](../tests/data/c53_audit_max2sat.wcnf) is exercised by `solver/tools/tests/test_c53_audit.py`.

The [subsumption queue](../tools/analysis/c53_queue.patch), [productive-rule revisit](../tools/analysis/c53_revisit.patch) and [immediate vivification](../tools/analysis/c53_vivsat.patch) patches are independent variants against the working tree. Apply one to a separate copy and rebuild. The [queue regression](../tests/c53_subsumption_queue.cc) includes build instructions and distinguishes the original and corrected implementations directly.

## Timing the repaired release directly

The [release timings](../results/c53_release_timing.csv) also include the primary circuit-debugging input as a separate row. The original eight-instance comparison used ordinary MaxACDC and C53 in the same repaired release binary (`65b978890dd1`), with one default-seed solve per mode per instance. C53 used early clause placement and the usual stopping rule. One worker ran all 16 solves serially, alternating which mode ran first across instances. Each process read an already decompressed WCNF. All returned models were valid and both modes agreed on every optimum. Total elapsed time over the eight instances was 24.36 seconds for ordinary MaxACDC and 31.91 seconds for C53. Preprocessing consumed 7.68 and 15.11 user CPU seconds respectively, while search consumed 16.10 and 16.40. These runs have their own CSV and are additional to the 277 runs above.
