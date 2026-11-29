# Why MaxACDC loses on SingleDay_2 and how to simplify it

On the default seed, ordinary MaxACDC proved cost 6,150 in 2,324 elapsed seconds. The same release and encoder proved it in **0.87 seconds end to end** when given an exact graph reduction of the original input. The plain MaxCDCL configuration went from 800 to **0.63 seconds**. Both configurations proved the same optimum on three seeds. All six reconstructed assignments passed a check against the original hard clauses and objective.

## What the encoder adds

The input `085bf43f01b852422f2804e3cfadc3e5` has one positive unit soft clause of weight one per variable. Each hard clause is of the form `(¬u ∨ ¬v)`. Its 10,555 vertices and 34,569 distinct hard pairs form a conflict graph. The vertices assigned true constitute an independent set. Their complement is a vertex cover, whose size is exactly the MaxSAT cost.

I compared the actual encoder dump with the graph. Its 6,741 non-unit clauses, including multiplicities, are exactly the closed-neighborhood clauses for vertices of degree one through five. Each requires that the vertex or one of its neighbors be selected. The 13 unit deductions select the 13 isolated vertices. If an independent set missed a whole closed neighborhood, adding its center would improve the objective by one. **Every optimum therefore satisfies every emitted constraint.** The encoder can discard suboptimal assignments and affect search without excluding a single optimum here.

| Vertex degree | Number of emitted non-unit clauses | Clause length |
|---:|---:|---:|
| 1 | 2,832 | 2 |
| 2 | 1,471 | 3 |
| 3 | 1,068 | 4 |
| 4 | 760 | 5 |
| 5 | 610 | 6 |

For a leaf `v` with neighbor `u`, the encoder adds `(v ∨ u)`. Together with the original `(¬v ∨ ¬u)`, this enforces `v = ¬u`. There are 1,848 distinct leaf edges, including 984 isolated edges for which both endpoints emit the same clause. This explains a large source of equivalences. Turning off only the non-strict constraints leaves the measured search-entry counts unchanged. Keeping only encoder units gives plain MaxCDCL's 13,959 clauses, 44,827 literal occurrences and zero equivalence substitutions, with the 13 isolated vertices fixed. Full encoding leads to 1,965 substitutions, 2,103 fixed variables, 26,153 clauses and 74,348 occurrences.

Another control removed duplicate encoder clauses and clauses containing a strictly smaller emitted clause. This preserved their conjunction and reduced the 6,741 emissions to 4,619. Only 15 clauses disappeared from the search-entry formula (26,153 to 26,138). All 103 tracked survivors, 1,965 equivalences and 2,103 fixed variables remained. Reducing the encoder's clause count in this way has little effect on the final formula. This control measured preprocessing only.

## Where the original proof spends its time

Both ordinary and plain preprocessing establish the same additive cost offset of 6,065. Both searches raise the lower bound to 6,129 before the final improvement to 6,150. Preprocessing takes about a third of a CPU second in either mode.

| Seed | Conflicts after first optimal model, plain / ordinary | Elapsed milliseconds per such conflict, plain / ordinary |
|---|---:|---:|
| Default | 763,837 / 2,182,945 | 0.91 / 1.00 |
| 1 | 1,554,978 / 2,204,389 | 0.86 / 0.98 |
| 2 | 1,325,629 / 1,117,740 | 0.89 / 1.00 |

On the default seed, 91.6% of the additional post-optimum conflicts were conflicts with the objective bound. The extra work is primarily the number of conflicts needed to prove there is no solution of cost 6,149. Seed 2 also pays more per conflict, but needs fewer conflicts and finishes earlier. Both configurations use the same branching heuristic, and the railway encoder creates no auxiliary variables. [Matched timings and conflict counts](../results/c53_railway_release.csv)

Two mechanisms have direct evidence.

- **Preprocessing changes the formula.** Only 103 tagged encoder clauses survive to search. The rest of ordinary MaxACDC's 26,153 clauses are untagged. Substitution rewrites 8,075 clauses and first-round variable eliminations fall from 7,342 to 3,842. Many more of MaxCDCL's clauses remain. In an earlier three-seed control, delaying the encoding reduced the number of substitutions to 89, yet the slowdown stayed near 1.6×. The substitution count alone does not explain the proof time. [Earlier preprocessing controls](results.md)
- **The surviving clauses also steer search directly.** A separate default-seed control completed ordinary preprocessing, recorded the same ordered state in both arms, and detached only the 103 surviving tagged clauses in one arm. None was a reason for a root assignment. The first incumbent already took a different number of conflicts (119 with the clauses, 103 without). With them detached, the solver found a cost-6,150 assignment after 107,358 conflicts. With them retained, ordinary search takes 144,723. The earlier witness satisfied the original WCNF and all the constraints. Both 120-CPU-second control runs ended before completing the proof. Detaching rewritten clauses relaxes the residual formula. This experiment establishes a change in search path, without assigning a fraction of the full slowdown to those clauses. The archived observer counted them in about 0.49% of measured clause reads and 8.81% of conflict explanations or lookahead contradictions on the default seed. [Control runs](../results/raw/c53_railway_103_ablation_20261128/runs.csv)

## An exact preprocessing improvement

The prototype recognizes a WCNF in which each variable has one weight-one preferred literal and each hard pair forbids two preferred literals simultaneously. It normalizes either objective polarity and applies three standard independent-set reductions. Each reduction records how to reconstruct an optimal assignment.

1. If the neighbors of a vertex form a clique, an optimum can select that vertex. At most one neighbor could have been selected, and swapping it for the vertex preserves independence. Remove the vertex and its neighbors. This includes isolated vertices and leaves.
2. If the closed neighborhood of `u` is contained in that of adjacent `v`, an optimum can omit `v`. Any solution selecting `v` can select `u` in its place. Remove `v`.
3. If `v` has exactly two nonadjacent neighbors `a,b`, fold the three into one new vertex adjacent to the outside neighbors of `a,b`. Selecting that new vertex reconstructs both neighbors. Leaving it out reconstructs `v`. This adds exactly one to the independent-set size relative to the reduced graph.

Strash discusses degree-two folding and clique-neighborhood reductions for maximum independent set. [On the Power of Simple Reductions for the Maximum Independent Set Problem](https://arxiv.org/abs/1608.00724)

The reductions produced 3,168 clique-neighborhood steps, 551 domination steps and 730 folds. They leave **1,427 vertices and 5,893 edges**. For the cover objective the fixed offset is **5,230**. Hence proving that the reduced optimum is **920** proves that the original optimum is **6,150**. The code takes neither an incumbent nor the known optimum as input.

| Solver | Original elapsed s, default | Reduced pipeline elapsed s, default | Reduced pipeline elapsed s, seeds 1 / 2 |
|---|---:|---:|---:|
| Plain MaxCDCL | 799.57 | 0.63 | 0.62 / 0.80 |
| Ordinary MaxACDC | 2,324.15 | 0.87 | 0.82 / 0.73 |

The reduced times include launching Python, reading and decompressing the WCNF, reducing it, writing the kernel, solving, lifting the model and checking its original objective and hard clauses. The six primary pipeline runs ran serially. The earlier original timings covered the solver process with an already decompressed WCNF. The default ordinary run spent 0.235 seconds in graph reduction and 0.493 seconds in the solver subprocess. A control that merely sorted and deduplicated the graph before re-encoding timed out after 25 CPU seconds in both solvers. Ordinary MaxACDC also timed out at that limit after the clique-neighborhood and domination reductions with folding disabled (3,577 vertices). These are lower bounds on those variants' solve times. [Pipeline measurements](../results/railway_vertex_cover.csv) · [Experimental driver](../tools/analysis/railway_vertex_cover.py)

On three further unit-weight railway inputs, the same rules reduced `MultiDay_0` from 113,116 to 4,697 vertices, `SingleDay_3` from 14,175 to 5,457 and `Subnetwork_7` from 10,736 to 6,046. All three remaining searches reached the 30-CPU-second cap. Two non-railway Max-Clique controls with negative preferred literals were recognized correctly and retained all their vertices. The subsecond full solve is established on `SingleDay_2`. The structure test is independent of the benchmark name.

## A second way to strengthen the proof

There is also a checkable certificate on the **original** graph. A fractional clique cover alone raises the lower bound from 6,129 to 6,145. Adding odd closed-walk inequalities raises it to 6,148 before branching. The final certificate combines these inequalities with nonnegative rational multipliers at each of 58 leaves of a binary branching tree. It also contains a feasible independent set of size 4,405. An integer-arithmetic checker verifies that no larger set exists, giving the matching objective 10,555 − 4,405 = 6,150. Generating the proof used the known target. Checking the supplied proof and witness takes about 0.2 seconds. [Certificate](../results/railway_6150_certificate.json.gz) · [Independent checker](../tools/analysis/railway_verify_certificate.py)

For MaxACDC, the immediate integration candidate is a structural check before encoding, initially on complete conflict-graph components that share no variables with other clauses. The existing solver handles the reduced graph and the recorded steps restore the original model. A more general research direction is to use certified objective-literal incompatibilities to strengthen lower bounds on mixed MaxSAT formulas. A proven incompatibility clique supports an at-most-one inequality even when the rest of the formula contains other clause types. The full-graph exchange and folding rules need stronger preconditions.

To reproduce the primary result from the repository root, use a fresh output directory.

```sh
python3 -I solver/tools/analysis/railway_vertex_cover.py data/mse/collection/files/085bf43f01b852422f2804e3cfadc3e5.wcnf.xz --mode ordinary --out /tmp/railway-cover-run
python3 -I solver/tools/analysis/railway_verify_certificate.py data/mse/collection/files/085bf43f01b852422f2804e3cfadc3e5.wcnf.xz solver/results/railway_6150_certificate.json.gz
```
