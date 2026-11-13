# Review of the brief: what B has that C lacks

Written on 12 November 2026 in answer to `solver/notes/c13_review_brief.md`. The review changed nothing that exists in the repository. This report is the only file it added, next to the brief; it is not committed.

Tags: **[V]** verified, with the file and line or the data; where the source is an offline model or one seed, it says so. **[H]** hypothesis. Line numbers are those of `solver/maxacdc/code/core/Solver.cc` unless another file is named. Bounds use the maximization view of the brief; "conflicts" are MaxCDCL's.

## 0. Summary

- The gap between B and C is not one effect. Half of it (52% of the summed logarithms of the five ratios) is one instance, `p2500`. There MaxCDCL's root simplification rewrites the written family before the search starts [V]; that B's advantage on `p2500` comes from this is hypothesis H1, not measured.
- For the rest there are two candidates whose mechanism is verified and whose size is not measured: A and C switch constraints off during the search, and the lookahead's second phase sees the family in B only. A third, the order in which B and C meet a constraint inside the first phase, is smaller.
- The rules of the first phase are not the cause. At every completed propagation C derives what the family clauses derive; the premise rule skipped nothing in four runs; with equal weights the explanation is forced.
- The grid's totals hide where a gain arises. A run is a sequence of tries, and work moves between its parts. Complete outputs for seeds 1 to 10 of plain, A and B already exist in `solver/results/raw/`; for C only seeds 1 and 2, and only on four of the six instances (none for `pm1s_80.1` and `maxcut-reg4_s7`).
- Two things in the constraints are used by none of A, B and C: a soft clause that a constraint forbids to falsify at a node, and the constraints with a negative bound.
- Three cheap tests need no code: a series with `-acdc-clauses=N` on `p2500` (5 CPU-minutes), C's runs for seeds 1 to 10 with the output kept (about 10 CPU-minutes), and runs that only refute, with `-init-ub` (25 CPU-minutes, with a caveat).

## 1. What was done

- My own reading of the brief, of Lemma L and of the code of the lookahead, the check, the counters, the root and `solve_`.
- Six independent readers, one per part of the code (second phase; variables removed during the search; the root; the first phase, as adversary of Lemma L; the main search and learning; the measure and the data). They were not told my suspects.
- Three skeptics, who tried to refute the claims the ranking rests on. Their corrections are worked into this text.
- Two fact-checkers, who checked 404 statements of this report against the code and the data. Every line number held; 34 statements were corrected, four of them wrong as first written (the spread of the second-phase share over seeds, the stale index, the level-0 literals before the final refutation, and the "`gone`" line of the dump).
- Solver runs, all with the frozen binary `solver/results/raw/c13_grid/maxacdc`, each under 10 seconds (0.6 to 7.1 seconds; the brief asks for no run "beyond a few seconds"):
  - by me: seed 1 of `p2500` (plain, A, C, B), `pm1s_80.1` and `maxcut-reg4_s4` (A, C, B), and five runs with `-acdc-dump -cpu-lim=1` for the constraints;
  - by the readers: seed 1 of `gnp-d16_s9` in A and C (run three times by three readers), `maxcut-reg4_s7` in A, B and C (the C run was cut by the 10-second limit and is not used), `maxcut-reg4_s4` with `-init-ub=36` in A, C and B, and `p2500` with `-acdc-fixed -acdc-lookahead -acdc-clauses=13`. One reader started the binary with `--help` by mistake; it waited for input for about two minutes and was killed.
- All these runs reproduce the conflicts of their rows in `c13_grid.csv`, so the runs are deterministic per seed [V].

## 2. The gap in numbers

- Ratio of the median conflicts B/C over 30 seeds [V `results/c13_grid.csv`]: 0.94 (`maxcut-reg3_s5`), 0.86 (`maxcut-reg4_s4`), 0.91 (`maxcut-reg4_s7`), 0.86 (`pm1s_80.1`), 0.60 (`p2500`). Geometric mean 0.83; without `p2500` 0.89. `p2500` is 52% of the summed logarithms, the three regular graphs 32%, `pm1s_80.1` 15%.
- B against C is a shift of the whole distribution [V]. At the first quartile the ratios are 0.91, 0.88, 0.91, 0.85, 0.71; at the third 0.92, 0.81, 0.83, 0.79, 0.61. B's spread is also narrower when the five instances are pooled (p = 0.02); per instance this is resolved on `p2500` only, and on `maxcut-reg4_s7` B is not narrower. On `maxcut-reg3_s5` B and C are not separated.
- On the two 4-regular graphs the step from A to C (0.80 and 0.91) is as large as the step from C to B (0.86 and 0.91) [V brief, appendix]. So the first phase gives there as much as everything B adds on top.
- The same seed does not give related conflicts in two configurations (rank correlations between −0.33 and +0.32), so the unpaired statistics of the brief are the right ones [V]. The seed acts only through the gates of the lookahead: the only active calls of `drand` are at 6480 and 6494 and at `FurtherLA.cc` 46 and 59 [V].

## 3. A run and its parts

The brief treats the conflicts of a run as the leaves of one tree (§2.3). They are not.

- `solve_` (8631 to 8886) makes a sequence of tries and prints one line per try with the cumulative conflicts [V]:
  - **lower-bound tries**, UB = 1, 2, 4, …: each is a refutation from the original clauses ("`UB=k fails`"); after each one every learned clause, elimination and equivalence is dropped (`cancelUntilBeginning`, 6893; called at 8795 only while no solution is known);
  - **improving tries**: once a try finds a solution ("`UB=k succs`"), one search goes on with UB set to each new solution's cost;
  - **the final refutation**: the last "`fails`" line.
- The tries before the first solution run under VSIDS. The rest starts under LRB with the phases of the best solution (8642 to 8654, 5251 to 5255) and goes back to VSIDS after 10⁹ ticks (8657 to 8725), a point that about a quarter of the grid's runs reach: `maxcut-reg3_s5` and `maxcut-reg4_s7` in every configuration, `pm1s_80.1` in B [V].
- Split over the 10 seeds for which outputs exist (medians; ratio B/A) [V, the existing outputs in `results/raw/c12_directions` and `c14_clauses`]:

  | instance | improving tries | final refutation | total |
  |---|---:|---:|---:|
  | `p2500` | 0.81 | 0.41 | 0.58 |
  | `pm1s_80.1` | 1.36 | 0.41 | 0.86 |
  | `maxcut-reg4_s7` | 1.17 | 0.70 | 0.88 |
  | `maxcut-reg4_s4` | 0.45 | 0.86 | 0.70 |
  | `maxcut-reg3_s5` | 0.44 | 1.26 | 1.08 |

  So against A, B gains in the final refutation on the dense instances and on `maxcut-reg4_s7`, and in the improving tries on `maxcut-reg4_s4`. For B against C there are only two seeds of C, on `p2500`, `maxcut-reg3_s5` and `maxcut-reg4_s4`, and one on `pm1s_80.1`.
- A against plain, final refutation: 1.46 on `pm1s_80.1` (resolved) and 1.23 on `gnp-d16_s9`, while the improving tries shrink (0.73 and 0.71). Equal totals hide opposite movements [V, same outputs].
- **Caution.** The parts trade off: in 16 of the 17 groups of 10 seeds, runs that reach the last solution later have shorter final refutations (rank correlations −0.18 to −0.93); in A on `p2500` the correlation is +0.44 [V]. So the split of a full run locates a gain only roughly.

## 4. Hypotheses, ranked by the share of the gap they could explain

### H1. B's root steps rewrite the family (`p2500`; up to about 40% of the gap)

**Claim.** B attaches the family before MaxCDCL's own root simplification. That simplification fixes soft clauses that the constraints imply and shortens the family. A and C hold the same constraints but never get these facts.

**For.**
- [V] Order at the start: `pcInit` (called at 6761, inside `addHardClausesForSoftClauses`, 8298) writes and attaches the family; `simplifyOriginalClauses` (8342, defined at 2368) then vivifies every original clause, the family included; the first `eliminate()` (8429) subsumes. None of these arms the check.
- [V output] `p2500`, B: 64 of the 500 soft clauses fixed as satisfied, the same in all 10 seeds with outputs; 43,835 clauses written, 43,707 after the vivification, 14,989 at the start of the search; 1,488 strengthenings in place (the counter `nbFlyRd`) before the first conflict. `pm1s_80.1`: 4 fixed; 35,948 to 33,404 clauses. `maxcut-reg4_s4`: none; 2,340 to 2,332. A, C and plain fix nothing.
- [V dumps] The property behind it: a term heavier than its bound. Its family clause has two literals and, for a term from a clause (ℓ_v ∨ u), is that soft clause itself. `p2500` has 52 such clauses in 11 constraints, 8 of them with bound 0 (the non-preferred literal of v occurs in one clause only, or in two or three whose terms cancel); 43 of the 52 are soft clauses of the instance, and they cover 45 of its 500 soft clauses, since three of them occur twice. `pm1s_80.1` has 4, from the two vertices of degree 2 (variables 69 and 71). The regular graphs and `gnp-d16_s9` have none.
- [V, offline model of the root steps] 17 or 18 of the other 19 fixed soft clauses on `p2500` follow from several constraints together. The vivification shortens 30,780 of the 42,335 family clauses. About a quarter of B's database on `p2500`, and about a tenth on `pm1s_80.1`, are clauses that unit propagation over the family as written does not reproduce. The model reaches 63 of the 64 and 15,110 of the 14,989 clauses, so it is close, not exact.
- [V grid] On `p2500` B is ahead of C at every quantile (0.60 to 0.78), as a start-up effect would give.

**Against.**
- [V] A and C enforce the two-literal clauses node by node (with bound 0, K1 and K3 are that clause); what they lack is that the soft literal is fixed, and the jointly implied facts.
- [V one seed] C with the 14 smallest families as clauses (41 of the 64 facts): 8,350 conflicts against 7,629 for C alone.
- [V] A's best seed on `p2500` (3,941) reaches B's median (3,890) with no root fact. B's lower-bound tries are only a little shorter (282 against 312 and 352 conflicts in seed 1; 0.91 of A's in the medians of 10 seeds, not resolved).
- [V] `pm1s_80.1` also has root-strengthened clauses, yet its B/C (0.86) equals that of `maxcut-reg4_s4`, where the root changes nothing.

**Predicts.** C plus the small families comes close to B on `p2500` and changes nothing on the regular graphs. The alternatives (H2, H3) predict that it stays near C.

**Cheapest test.** No code. `p2500`, seeds 1 to 30, `-acdc-fixed -acdc-lookahead -acdc-clauses=N` and `-acdc-fixed -acdc-clauses=N` for N = 13, 22, 100, 1000. By the model: N = 13 writes 14 constraints as 97 clauses and fixes 41 soft clauses; N = 22: 19 constraints, 186 clauses, 45 fixed; N = 100: 45, 1,617, 59; N = 1000: 89, 19,444, 63. 240 runs, about 5 CPU-minutes. Read `nbSatSoftLits` and the conflicts. This does not separate the root facts from the reach of the written clauses in the search; that needs a switch that attaches the family after `initialization()`.

**Share.** At most what `p2500` has beyond the other four instances, about 40% of the gap. H2 competes for the same excess.

### H2. A and C switch constraints off during the search (size not measured; the broadest mechanism)

**Claim.** When MaxCDCL substitutes or eliminates a variable, the check and the counters skip every constraint that mentions it, as its own variable or as a term, for the rest of the try, and after the first solution for the rest of the run. B's clauses are rewritten and stay.

**For.**
- [V] `pcGone(v)` (10077 to 10081) is true when v is eliminated or has a representative. `pcCheck` returns at 10246 and 10251, `pcCheckPref` at 10328 and 10334; `lkBegin` marks the constraint dead for the call (9714 to 9722).
- [V] Two routes. Equivalent literals: found by probing (`failedLiteralDetection`, 1400, called from `simplifyAll`; the representative is set at 1308 to 1311) or by subsumption of two binary clauses (`Solver.h`, about 1655 to 1699); substituted by `eliminateEqLits_` (1660 to 1887), which marks the variable eliminated (1833 to 1834) and rewrites its clauses, B's family included (`eliminateEqLit`, 1573 to 1631). Elimination by resolution (`EliminateVars.cc`), which prints nothing in this build.
- [V] The replaced variable is a variable of F whenever one is in the equivalence; if the other side is a soft literal, the soft literal becomes the representative (1298 to 1302, 1767 to 1789).
- [V] On the probing route the constraint is off from the detection, while the variable is still assigned, until the next substitution. On the subsumption route detection and substitution are the same call.
- [V] A constraint comes back only through `cancelUntilBeginning`, that is, after a failed try before the first solution (8791 to 8795). After the first solution a gone variable stays gone. A variable eliminated before the search is gone for the whole run.
- [V code and dumps] How it spreads: when a variable y is fixed at level 0, each soft clause (x ∨ y) whose y-literal is false leaves the two binary clauses that make x equivalent to its soft literal; the next `eliminate()` replaces x. Per fixed variable, the constraints that mention a variable replaced in this way are on average 5% (`maxcut-reg3_s5`), 13% (`maxcut-reg4_s4`), 41% (`p2500`), 59% (`pm1s_80.1`), 93% (`gnp-d16_s9`).
- [V, 10 seeds of A] Variables substituted by the end of a run, medians: 4.5 (`p2500`), 19 (`pm1s_80.1`), 7 (`maxcut-reg3_s5`), 10 (`maxcut-reg4_s4`), 4 (`maxcut-reg4_s7`), 21 of 60 (`gnp-d16_s9`). 45 of the 60 runs substitute variables after the last solution, 2 of them also between the first and the last solution; 14 runs substitute none and one only in a lower-bound try. If that many variables were gone at random, about 40%, 89%, 12%, 33%, 15% and 100% of the constraints would mention one.
- [H, from the clause counts 1,896 to 1,900 and a model of the elimination test] On `pm1s_80.1` variables 69 and 71 are eliminated before the search, so 6 of the 80 constraints are off from the first conflict in every run of A and C. They are the two constraints that give B its four root facts.
- [V, stats lines of the saved outputs, seeds 1 to 10] The loss shows in the check's activity: on `p2500`, A, the four runs without a substitution after the lower-bound tries force 10.6 to 13.0 literals per conflict, the six with one 6.1 to 9.8.
- [V] It fits the split of §3: on the dense instances B's gain over A is in the final refutation (0.41), and A's final refutation is longer than plain's on `pm1s_80.1`.

**Against.**
- [V grid] A cost in conflicts is not resolved. On `p2500` the third of the runs with the least check activity needs 1.14 times (A) and 1.24 times (C) the conflicts of the rest (p = 0.16 and 0.09). On `pm1s_80.1` and `gnp-d16_s9` that third needs no more conflicts than the rest: 0.92 and 1.00 times in A, 0.84 and 0.88 times in C (p = 0.03 and 0.04 for C).
- [V] The four `p2500` runs of A without a substitution after the lower-bound tries still need a median of 6,225 conflicts against 3,802 for B, so most of that gap is something else.
- [V one seed] On `maxcut-reg4_s4` the final refutations of A, C and B are equal (13,084, 13,155, 13,539).
- Nothing dates a substitution inside the final refutation. Reverse causation is possible: a long refutation fixes more variables.
- It hits A as much as C.

**Predicts.** The number of live constraints falls in steps after the last solution, steeply on the dense instances. With a repair, A and C improve on `p2500`, `pm1s_80.1` and `gnp-d16_s9` (A falls below plain on the last two); B and `maxcut-reg3_s5` do not move.

**Cheapest test.** (1) Existing outputs, no run: the "`eqLits`" lines of seeds 1 to 10 of A against the conflicts of the final refutation (done by a skeptic: no resolved link). (2) Counters without a change of behaviour: the conflict count on the "`eqLits`" line and at the detection; the constraints alive at each lookahead call (in C `lkBegin` already marks the dead ones; A needs the same loop); the early returns of the check. One rebuild; seeds 1 to 10 of A and C on the six instances, about 15 CPU-minutes. (3) The repair as a switch.

**A sound repair** (argument only). (a) Skip only the gone term. The weights are positive, so the constraint without the term is implied, and each explanation is still a family clause. The term must be skipped before its value is read: a replaced variable keeps a stale value after a solution (5547 to 5549). (b) For a substituted variable read the representative at check time, while it is not itself eliminated. The equivalence holds for the improving assignments of the current try. The explanation then holds the representative's literal, usually a soft literal, so the conditions of Lemma L and `lkCheckExplanation` must allow one. (c) Between detection and substitution, test "eliminated" and not the representative. A constraint whose own variable is eliminated by resolution stays lost.

**Share.** Not measured. Between zero and about 20% of the `p2500` part; unknown on `pm1s_80.1`. It is a candidate for two points of the brief: C does nothing on `gnp-d16_s9` (§7.1 item 3), and A does not resolvably beat plain on `pm1s_80.1` and `gnp-d16_s9` (§5 and the appendix). Against that reading: on these two instances the runs with the least check activity are not the longer ones (see "Against").

### H3. The second phase of the lookahead sees the family in B only (mechanism verified, gain not shown)

**Claim.** The second phase tests a group of 2 or 3 soft clauses, of which at least one is false, by cases: it assumes one member false and looks for one more contradiction. A positive clause (v ∨ u) assumed false has both literals false, which is the state in which the constraints of v and of u act. B's clauses fire there; C's counters are off.

**For.**
- [V] `lkEnd()` (6690, 9728) clears `lkInCall` before `furtherLookahead` (6693); the hook needs it (5872). B's family clauses are on the watch lists that `propagateForLK(true)` reads (`FurtherLA.cc` 174). Every success of the second phase is a UB-cut (`FurtherLA.cc` 68 to 72; 6693 to 6712).
- [V dumps] On the regular graphs every term is "neighbour false" with weight 2 and the bound is 3 or 2. A falsified positive clause makes K1 force every other open neighbour of both end points.
- [V one seed] Share of the UB-cuts completed by the second phase: `maxcut-reg4_s4` A 16%, C 18%, B 29%; `p2500` 43%, 35%, 49%; `pm1s_80.1` 70%, 75%, 81%; `maxcut-reg3_s5` at most 1%. In B the second phase is admitted by its gate more often (`maxcut-reg4_s4`: 78% against 54% and 43%) and is asked for more groups (1.83 against 1.49 and 1.37).
- [V, the ten saved seeds of A and of B] The shift of that share is robust: B's lies above every value of A on `maxcut-reg4_s4` (26 to 36% against 12 to 23%), `maxcut-reg4_s7` (28 to 35% against 17 to 23%) and `p2500` (44 to 54% against 25 to 43%), and overlaps with A's on `pm1s_80.1` (76 to 83% against 65 to 82%) and `maxcut-reg3_s5`. C's two seeds on `p2500` (35%, 41%) and `maxcut-reg4_s4` (18%, 23%) are below B's lowest value.
- [V] Where the second phase is idle (`maxcut-reg3_s5`), B and C are not separated.

**Against.**
- [V] The share says where the last group of a call came from, not which phase did the bounding. [V one seed] In the two runs without improving tries (`maxcut-reg4_s4`, seed 1, `-init-ub=36`) B has 26% more second-phase cuts than C (3,306 against 2,620) and 13% fewer first-phase cuts (5,747 against 6,596); the total is 1.8% lower.
- [V one seed] On `maxcut-reg4_s4` the final refutation is not shorter in B: 13,539 against 13,155 in the full runs, 8,215 against 7,952 from a cold start.
- [V] On the 4-regular graphs the first phase alone (A to C) gives as much as everything B adds (C to B).
- [V] The direct trigger exists for the positive clauses only, half of the soft clauses. And the rules are not idle in the first phase: in C on `maxcut-reg4_s4` they force about 50 literals per call.

**Predicts.** C with the counters kept on in the second phase moves to B where the second phase completes many cuts.

**Cheapest test.** (1) No code: C on the six instances, seeds 1 to 10, with the output kept (about 10 CPU-minutes); the second-phase counters of plain, A and B for those seeds exist. (2) The switch: `lkEnd()` moved behind `furtherLookahead`, the counts set back after `FurtherLA.cc` 180 and after 255 and nowhere between two assumptions of a case. Every reset of the second phase cuts the trail back to the same `trailRecord` (6553), so the counts of the start of the call stay right [V]. Lemma L then needs (M) for the second phase, which the notes do not grant: a reading of `testCore`, `setCore` and `seeUnlockLits`, or the harness.

**Share.** Unknown. It can only concern the two 4-regular graphs (25% of the gap) and `pm1s_80.1` (15%), and part of `p2500`.

### H4. Inside the first phase B and C meet a constraint in a different order (small, sign unknown)

- [V] C's hook runs after the whole clause pass of a literal and not at all when that pass ended in a conflict or a falsified soft literal (5872). B's family clauses were attached before the soft-literal clauses (6761 before 6784) and are met in watch-list order.
- So where a soft clause's definition and a rule imply the same literal, C records the definition, and its soft literal enters the group. Where a falsified soft literal and a constraint's conflict coincide, C reports the falsification and B may report the conflict.
- [V] The size of a group matters twice: groups of more than 3 soft literals are dropped at the next call (`ForInc.cc` 41, 61 to 64), and only groups of 2 or 3 feed the second phase (`FurtherLA.cc` 18 to 30).
- Against: no direction is known, and the clauses that the lookahead learns in the first phase are about as frequent per call in C as in B: on `p2500` 7.6% and 13.9% of the calls in C's two seeds against 12 to 15% in B's ten; on `maxcut-reg4_s4` 1.4 to 1.5% against 1.3 to 1.7%.
- Test: a counter of group sizes at `setCore`, per phase, and one at 5872 for "hook skipped although K2 applies". B and C on `maxcut-reg4_s4`, 10 seeds, 2 CPU-minutes.

### H5. B's larger database changes MaxCDCL's schedules (`pm1s_80.1` only, sign unknown)

- [V] The search alternates LRB and VSIDS on a clock of ticks; the first phase lasts 10⁹ ticks (8657 to 8725). On `pm1s_80.1` B needs about 238,500 ticks per conflict after the root against 15,825 in A. 26 of B's 30 runs pass 10⁹ ticks after the root; of the 10 saved B outputs 8 switch to VSIDS for their last conflicts, and no saved run of A or C does. On that instance B against C is partly a comparison of two heuristics.
- [V] MaxCDCL's elimination runs one round instead of three when there are more than 20 clauses per variable (`EliminateVars.cc` 1376), which is the case for B on `p2500` and `pm1s_80.1`.

### H6. The check's conflict clauses list all true terms (a few percent at most, `p2500`)

- [V] `pcCheck` puts every true term into its conflict clause (10260 to 10276). With equal weights the reasons of forced literals are minimal; only conflicts can be supersets. Conflicts of the check are 19% of A's conflicts on `p2500`, 15% on `gnp-d16_s9` and at most 2% elsewhere.

### Dismissed, or too small to matter here

- **The premise rule.** `lk_skipped` is 0 in four C runs [V]. It does not count the skipped conflict of two literals (10003), and it says nothing on inferences that were never tried.
- **The choice of the explanation.** All weights are equal except in 16 constraints of `p2500` [V dumps], so K1 has no choice.
- **The stale trail index** (brief §6 item 7). Every enqueue gives a fresh index (3260; 2815 to 2818 after a backjump). One path leaves a stale index on literals that stay on the trail: `collectDynVars` (7935 to 7941) takes the dynamic variables of MaxCDCL's cardinality encoding off the level-0 trail and moves the later literals down. It needs at most 200 active soft literals (`Sinz.cc` 687), so it does not occur on the panel (`dynVars 0` in every output) and can occur on the small instances of the harness; there a level-0 fact can sort after a literal of the call [V]. With equal weights K1 has no choice in any case.
- **Literals fixed at level 0 without the check: not dismissed, probably small.** A literal that an unarmed propagation takes off the trail is never checked; what a constraint would draw from it is drawn only when a later armed propagation touches the same constraint (4501 to 4524, 3611). In seed 1, A and C have no level-0 literal before the final refutation. Over the ten saved seeds of A this fails on `p2500` (five runs, 1 to 11 level-0 literals at solutions) and once on `gnp-d16_s9` (17 at the last solution); on `pm1s_80.1` and the Max-Cut graphs A has none [V]. Those level-0 literals also start the spread of H2 before the last solution in these runs.
- **The gate as the reason why C gains nothing over A.** MaxCDCL does book a lookahead call that ends in a learned clause as a failed call (6516, 6532, 6608 to 6635), and such calls are 8 to 15% of the calls of C and B on `p2500` against under 1% in A. But the gate closes as much in A: calls declined by the gate's random draw (`#skipBypr`) per conflict are 0.20 in A, 0.18 in B and 0.03 in plain (`p2500`, 10 seeds; all skipped calls, `#skip`, are 0.86, 0.90 and 0.81), and C makes more calls per conflict than A. The gate separates plain from A, not A from C [V].

## 5. Unused by A, B and C alike

### U1. A soft clause that a constraint forbids to falsify at a node

- **Statement.** Let ℓ_v be not true at a node, let U be the true terms of C(ℓ_v), and let c = (ℓ_v ∨ u) be a soft clause whose term "u false" is open with w(U) + w > b_v. Then every admissible assignment below the node satisfies c, so its soft literal p_c can be fixed there.
- **Proof.** If an admissible assignment below the node had ℓ_v and u false, the term would be true together with U, and the true terms would weigh more than b_v with ℓ_v false. ∎ As a clause it is (p_c ∨ ¬U′) for a minimal U′ ⊆ U with w(U′) + w > b_v (U′ = U when the weights are equal): the resolvent of the family clause (ℓ_v ∨ u ∨ ¬U′) with the two binary clauses of p_c. It is the family written over the soft literal.
- **Why nobody has it.** With ℓ_v and u open the family clause is not unit, so unit propagation derives nothing, in B as in C. B gets these facts at the root (of the 64 soft clauses of H1, the 45 with U empty and the 19 that the root derives beyond them) and inside the cases of the second phase; C nowhere; below the root neither.
- **What it could change.** The lookahead would stop treating c as a clause that may absorb one unit of cost: it would leave the groups, a group of two that contains it would become a certain falsification of the other clause, and it would not be assumed false in the second phase. No propagation over original variables is added: K1 and K3 already act as the clause (ℓ_v ∨ u).
- **How often.** On the regular graphs an open vertex with one false neighbour has all its other positive clauses in this state [V dumps]. How many soft clauses are in it at the nodes of a search is not measured.
- **Test.** A counter in `lkBegin`, where C has the counts: free soft literals in this state, and groups of 2 or 3 that contain one. Four instances, 3 seeds, under 1 CPU-minute.

### U2. Constraints with a negative bound

- [V] A negative bound says that ℓ_v is true. `pcInit` drops such a constraint in every configuration (9613 to 9616) and nothing fixes the literal. `p2500` has two (variable 41, a pure literal, and variable 86); the other panel instances have none. By `results/c14_families.csv` they occur in 13 of the 17 2-SAT instances of Borchers and in all `gnp-d4` and `gnp-d6` instances.
- By an offline model, with the two units B's root would fix one more variable and 12 more soft clauses on `p2500`.
- Test without code: a copy of `p2500` with the two hard unit clauses, written outside the repository; plain, A, B, C, 30 seeds, 3 CPU-minutes. The optimum must stay 44.

### Two further ideas, not examined

- Sums of constraints (ticket C08).
- Testing the non-preferred value of a variable inside the bound computation: a constraint acts when its preferred literal is false, and the first phase rarely makes one false.

## 6. Defects and deviations

1. A whole constraint is dropped when one of its variables is gone (10246, 10251, 10328, 10334, 9714 to 9722); on the probing route already from the detection (10080 with 1308). See H2.
2. Constraints with a negative bound are dropped (9613). See U2.
3. B is not "the unchanged solver on D plus Fam(K)" on `p2500` and `pm1s_80.1`: the root vivifies, strengthens and subsumes the family before the context is saved (8342, 8429, 8471 to 8484). The remark on way (a) after Lemma L, and §0 of the brief, describe the clause set as written.
4. Lemma L's remark calls the second phase "not covered, and unchanged" (`practical_design_notes.md`, line 271). In C the second phase is not independent of the constraints: it tests the groups that the first phase built with the rules, and clauses learned from them are stored. The exactness argument needs (M) for the second phase as well. No fault was seen in the code.
5. At decision level 0 the hook stops after the first falsified soft literal of a propagation, while clause propagation goes on (5770, 5859 to 5863, 5872). Sound; level-0 calls only.
6. Counters that mislead: `lk_ub_cuts_used` also counts UB-cuts of the second phase, because `lkCallUsed` is not cleared before it (6700 with 9783 to 9788); `lk_skipped` misses the skip at 10003; `checks` and `checks_pref` count a check that returns because a term is gone (10247 before 10251, 10329 before 10334).
7. The trace of step 7a covers the first phase only (6571, 6604, 6645), so the by-product "6 to 24% of the contradictions need more than plain propagation" says nothing on the second phase.
8. The "`gone`" line of `-acdc-dump` is printed in `pcInit` (9566 to 9571), after the elimination of the parsing stage (`simp/Main.cc` 397) and before the first elimination of the search stage (8429). So it lists only variables that occur in no soft clause (non-empty on 13 instances of `results/c14_families.csv`, empty on the panel) and never a variable that MaxCDCL eliminates or substitutes later.
9. The second phase has an outcome that no counter records: with fewer small groups than missing ones it returns before anything is counted (`FurtherLA.cc` 32).
10. With `-init-ub` the solver prints "`s OPTIMUM FOUND`" for any bound that it fails to improve, also one below the optimum (`simp/Main.cc` 352 to 353, 436); `c13_grid.py` would book such a run as solved.
11. **Possible defect, read and not executed.** MaxCDCL can lower the level of a true literal and replace its reason by a learned clause (4938 to 4945). If the literal was forced by the check, `pcFreeReasons` later frees the variable's current reason, which is then the learned clause (10192 to 10195): at once if the next backjump goes below the new level, or after the branch marked "not expected" (10187 to 10190) if it stops between the new and the old level. One learned clause would be marked deleted while attached, and the temporary clause would never be freed; no wrong answer follows from the reading (deleting a learned clause is sound). I read the first half myself: 4940 to 4944 do replace the reason in place. A counter in `pcFreeClause` for a learned clause (the condition of the assert at 10171) would show whether the path is ever taken; a counter in the "not expected" branch alone can miss it. In a debug build that assert, or the `assert(false)` at 10188, would fire.
12. Provenance. The frozen binary of the grid was copied at 20:07:36 on 11 November (sha 8ea6415539de). `Solver.cc` was changed at 20:14:04 and the working binary rebuilt at 20:14:07 (sha 6ae9377f294e). The line numbers here are those of the newer source; what changed in between is not recorded.

## 7. The brief: places that are unclear or wrong

- §2.3, "conflicts are the leaves of the tree": a run is five to seven refutations from scratch plus one search that finds the solutions and ends with the final refutation (§3 here). The brief never describes the tries.
- §0 and §7.1 item 1, "B minus C should not be inference power in phase 1": true for the rules. It does not hold for B as it runs on the dense instances (defect 3), and the order differs (H4).
- §3.2, row `simplifyAll`, "the family clauses are not vivified themselves": true there; at the root they are (8342), and that is the root effect.
- §3.2 last row and §7.2, "eliminated variables": the common route is the substitution of equivalent literals, and `-acdc-dump` cannot show which constraints go during a run (defect 8).
- §0 and §2.3, "regulated by its own recent success": what is held in the band is the cumulative rate (twice the UB-cuts plus the quasi-conflicts, over twice the calls) since the start of the run; only the table per gap and level is recent. So §6 item 2 and §7.1 item 2 ("the success rate per call is flat") are flat by construction.
- §6 item 3: the 53% of UB-cuts that "used" a constraint on `gnp-d16_s9` may measure dead constraints, not saturation; and the figure mixes the two phases (defect 6).
- §7.2, "there are no data per phase for A, B and C": complete outputs exist for seeds 1 to 10 of plain (`results/raw/c12_reasons`), A (`c12_directions`) and B (`c14_clauses`), and for seeds 1 and 2 of A and C on four instances (`c13_profile`; none for `pm1s_80.1` and `maxcut-reg4_s7`). They agree with the grid's rows in every counter the grid has.
- §2.2, "b_v ≥ 0": negative bounds occur and are dropped.
- Appendix, instructions (B against A 1.51 on `p2500`; §5 gives 1.8 for the dense class): a regression over B's 30 seeds puts 34% of its median instructions (22 to 45%) into a part that does not grow with the conflicts. On `p2500` this fits the root steps: B's simplification ticks are nearly the same in all seeds and 42% of its ticks. Without that part B costs what A costs; per additional conflict B's instructions are 1.74 times A's, for half the conflicts. On `pm1s_80.1` the intercept is 43%, but the root's ticks are 8% of B's there and A's own intercept is 21%, so the split is less sure; per additional conflict B's instructions are 1.9 times A's, so B loses there also per conflict [V grid].
- §0, "82 to 89% of all conflicts are UB-cuts": on `p2500` and `gnp-d16_s9` it is 71 to 82% in A and C, since 14 to 21% of the conflicts there are conflicts of the check.
- §6 item 7: the stale index has one source, `collectDynVars` (7935 to 7941), which needs the cardinality encoding of small instances (at most 200 active soft literals). It cannot occur on the panel.

## 8. Tests, cheapest first

| test | decides | needs | machine time |
|---|---|---|---|
| the "`eqLits`" and "`UB=`" lines of the existing outputs | where A and B spend their conflicts (done, §3) | nothing | none |
| `p2500` with `-acdc-clauses=N`, with and without `-acdc-lookahead` | H1 | existing switch | 5 CPU-minutes |
| C on the six instances, seeds 1 to 10, output kept | H3 (second-phase counters), H2 (substitutions), the split for C | nothing | about 10 CPU-minutes |
| A, B, C with `-init-ub=<optimum>`, 30 seeds, last try only | whether B refutes in fewer conflicts than C | existing switch; the last try starts cold and runs under VSIDS for its first 10,000 conflicts, unlike the grid's | 25 CPU-minutes |
| a copy of `p2500` with the two hard units | U2 | no code | 3 CPU-minutes |
| counters: constraints alive per lookahead call; conflict count at each substitution | H2 | one rebuild, no change of behaviour | 15 CPU-minutes |
| counters: group sizes per phase; hook skipped although K2 applies; soft clauses in the state of U1 | H4, U1 | one rebuild | 3 CPU-minutes |
| switch: the counters kept on in the second phase | H3 | code and the harness | 10 CPU-minutes after the harness |
| switch: a gone term is skipped, not the constraint | H2 | code and the harness | 10 CPU-minutes after the harness |

## 9. Where things are

The first two items are in the session's scratch folder, which is temporary.

- Saved solver outputs and dumps (seed 1): `/private/tmp/claude-501/-Users-konstantin-kutzkov--claude-spares-spare-6t9tZd/f7fb5c80-ab9e-4f02-80af-53e21b910da5/scratchpad/looks/`.
- The readers' and skeptics' scratch scripts and outputs, among them the offline model of the root steps (`root/`) and the split of the existing outputs (`skeptic/phases.py`): `/private/tmp/claude-501/-Users-konstantin-kutzkov--claude-spares-spare-6t9tZd/f7fb5c80-ab9e-4f02-80af-53e21b910da5/scratchpad/agents/`.
- The six readers' full reports: `/Users/konstantin.kutzkov/.claude/projects/-Users-konstantin-kutzkov-Desktop-max-2-sat/f7fb5c80-ab9e-4f02-80af-53e21b910da5/subagents/workflows/wf_13178d74-560/journal.jsonl`. The three skeptics' verdicts: the same folder, `wf_16b52dde-29c/journal.jsonl`.
