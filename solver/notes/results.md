# Results

Measurements on this Mac with Release builds. Each section names its ticket and date; T18 adds the full ablation.

## T12: C(v) on random Max 2-SAT (3 November)

Setup:
- Every run starts from the local-search incumbent (`--ls`).
- Nodes are summed over seeds 1–3 of each family, and times are search times in seconds, also summed.
- "jw" is `--value=jw`, "prune" is `--prune`. Plain "prune" keeps the old value order, so v = 0 is preferred everywhere.
- Families: `gen.py gnp` (Max 2-SAT with random signs on G(n, p) with average degree d), `gen.py paper` (the paper's random models), and `gen.py maxcut` (G(n, p), ±1 weights).

When the incumbent is optimal from the start, the value order does not change the tree: pruning depends only on the node and the LB. So the step from "jw" to "jw prune" is the effect of C(v) alone. "jw" differs from the first column only where local search missed the optimum.

### Unit cancellation (`--ub=units`, the Milestone 1 default)

| family | nodes | jw | jw prune | prune | time | jw prune time |
|---|---:|---:|---:|---:|---:|---:|
| gnp n=40 d=4 | 143,109 | 143,109 | 4,769 | 10,713 | 0.01 | 0.00 |
| gnp n=60 d=4 | 20,613,853 | 5,182,373 | 88,959 | 1,403,599 | 1.29 | 0.01 |
| gnp n=50 d=6 | 1,288,087 | 1,288,087 | 98,651 | 335,391 | 0.12 | 0.01 |
| gnp n=30 d=10 | 46,363 | 46,363 | 27,839 | 34,525 | 0.01 | 0.01 |
| gnp n=25 d=16 | 35,261 | 35,261 | 25,475 | 30,253 | 0.01 | 0.01 |
| paper unbiased n=40 | 6,258,461 | 6,068,837 | 2,246,701 | 3,291,849 | 1.97 | 0.98 |
| paper biased n=40 | 15,292,145 | 15,292,145 | 7,370,641 | 11,094,917 | 4.89 | 3.85 |
| Max-Cut n=40 d=10 | 16,765,779 | 16,845,637 | 8,705,843 | 11,323,807 | 4.24 | 3.60 |

With failed literals (`--ub=failed`), the trees at these sizes are already small, from 3 to 2,275 nodes per family. C(v) changes them only on gnp n=60 d=4, from 585 to 519 nodes.

### Failed literals (`--ub=failed`) on larger instances

Setup:
- Runs time out after 300 s, and seven of them ran in parallel on the 14 cores.
- Local search misses the optimum on most of these instances. The value order then decides when the optimum is found, so "jw" alone changes the tree too. On gnp n=150 d=4, seed 3, the run without switches takes 134,369 nodes, "jw" takes 6,442,667 and "jw prune" takes 8,585.

| family | solved | nodes | jw solved | jw nodes | jw prune solved | jw prune nodes | time | jw time | jw prune time |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| gnp n=150 d=4 | 3 | 192,875 | 3 | 6,674,863 | 3 | 57,431 | 4.25 | 69.50 | 1.78 |
| gnp n=200 d=4 | 1 | 5,556,109 | 2 | 7,189,900 | 3 | 1,597,951 | 144.81 | 287.09 | 42.21 |
| gnp n=110 d=6 | 3 | 319,151 | 3 | 131,491 | 3 | 33,589 | 18.57 | 8.19 | 2.13 |
| paper unbiased n=50 | 3 | 29,425 | 3 | 23,779 | 3 | 23,777 | 21.19 | 17.92 | 19.56 |
| Max-Cut n=70 d=10 | 3 | 90,493 | 3 | 88,771 | 3 | 88,739 | 69.86 | 68.09 | 74.96 |

Nodes and times cover the solved runs only.

### Summary

- With unit cancellation, C(v) cuts the trees by 13–230 times on the sparse families (d = 4 and 6) and by 1.4–2.8 times on the dense ones.
- Search time falls less than the nodes on the dense families, because a node costs about 60% more with the constraints. On Max-Cut, for example, there are 1.9 times fewer nodes but only 1.2 times less time.
- With C(v), the Jeroslow–Wang orientation needs fewer nodes than v = 0 on every family.
- With failed literals, C(v) still cuts the sparse trees 3–10 times and solves all three gnp n=200 d=4 seeds, against one without it. On the dense families (the paper's model, and Max-Cut with d = 10), it removes almost no nodes and costs about 10% time.

## T14: the running sum check (3 November)

Setup:
- The instances and the setup are the ones of T12.
- Every run uses `--ls --value=jw --prune`, and "+ sum" adds `--sum-check`.
- Nodes are summed over seeds 1–3.

| family | units | units + sum | failed | failed + sum |
|---|---:|---:|---:|---:|
| gnp n=40 d=4 | 4,769 | 3,857 | 3 | 3 |
| gnp n=60 d=4 | 88,959 | 79,429 | 519 | 519 |
| gnp n=50 d=6 | 98,651 | 76,007 | 65 | 65 |
| gnp n=30 d=10 | 27,839 | 18,255 | 131 | 131 |
| gnp n=25 d=16 | 25,475 | 14,383 | 147 | 147 |
| paper unbiased n=40 | 2,246,701 | 1,177,937 | 1,905 | 1,905 |
| paper biased n=40 | 7,370,641 | 2,504,735 | 1,967 | 1,967 |
| Max-Cut n=40 d=10 | 8,705,843 | 8,343,851 | 1,881 | 1,881 |

Failed literals on the larger instances of T12:

| family | failed | failed + sum |
|---|---:|---:|
| gnp n=150 d=4 | 57,431 | 57,061 |
| gnp n=200 d=4 | 1,597,951 | 1,597,497 |
| gnp n=110 d=6 | 33,589 | 33,541 |
| paper unbiased n=50 | 23,777 | 23,741 |
| Max-Cut n=70 d=10 | 88,739 | 88,733 |

Summary:
- With unit cancellation, the sum check removes the most on the dense families: 1.5–2.9 times fewer nodes. The paper's classes gain the most (biased: 2.9 times, with search time down from 3.04 s to 1.18 s), and Max-Cut gains least (1.04 times, slightly slower).
- With failed literals, it removes under 1% of the nodes on every family, and the times are unchanged within noise.

## T13: constraint propagation (3 November)

Setup:
- The instances and the setup are the ones of T12.
- Every run uses `--ls --value=jw --prune`. "+ prop" adds `--propagate`, and "+ prop + sum" adds `--sum-check` as well.
- Nodes and search times are summed over seeds 1–3.

Unit cancellation:

| family | nodes | + prop | + prop + sum | time | + prop time | + prop + sum time |
|---|---:|---:|---:|---:|---:|---:|
| gnp n=40 d=4 | 4,769 | 1,535 | 1,535 | 0.00 | 0.00 | 0.00 |
| gnp n=60 d=4 | 88,959 | 8,617 | 8,617 | 0.01 | 0.00 | 0.00 |
| gnp n=50 d=6 | 98,651 | 15,669 | 15,543 | 0.01 | 0.00 | 0.00 |
| gnp n=30 d=10 | 27,839 | 7,503 | 6,805 | 0.00 | 0.00 | 0.00 |
| gnp n=25 d=16 | 25,475 | 14,195 | 10,129 | 0.01 | 0.01 | 0.01 |
| paper unbiased n=40 | 2,246,701 | 872,151 | 644,429 | 0.68 | 1.00 | 0.70 |
| paper biased n=40 | 7,370,641 | 2,394,691 | 1,250,419 | 2.59 | 3.85 | 1.85 |
| Max-Cut n=40 d=10 | 8,705,843 | 1,906,595 | 1,901,699 | 2.52 | 2.01 | 2.19 |

Failed literals on the larger instances of T12:

| family | nodes | + prop | + prop + sum | time | + prop time | + prop + sum time |
|---|---:|---:|---:|---:|---:|---:|
| gnp n=150 d=4 | 57,431 | 12,311 | 12,311 | 1.09 | 0.26 | 0.26 |
| gnp n=200 d=4 | 1,597,951 | 93,915 | 93,915 | 29.29 | 2.35 | 2.38 |
| gnp n=110 d=6 | 33,589 | 12,583 | 12,583 | 1.40 | 0.54 | 0.55 |
| paper unbiased n=50 | 23,777 | 23,739 | 23,703 | 13.01 | 13.17 | 14.70 |
| Max-Cut n=70 d=10 | 88,739 | 71,675 | 71,675 | 58.75 | 48.05 | 48.87 |

On the small instances, failed literals leave trees of 3 to 1,967 nodes, and propagation changes them by at most 2 times (gnp n=50 d=6: 65 to 37 nodes).

Summary:
- Propagation is the strongest addition so far on the sparse families. With failed literals it cuts the trees 2.7–17 times and the time 2.6–12 times. Compared with the failed-literal search without C(v) in T12, gnp n=200 d=4 goes from one seed solved in 300 s to all three in 2.4 s.
- On the paper's classes with unit cancellation, propagation saves nodes (2.6–3.1 times) but makes each node 4–5 times as expensive, so on its own it is slower. With the sum check added, the biased class is 1.4 times faster than with C(v) alone, and the unbiased class takes about the same time. With failed literals, neither changes the paper's class.
- On Max-Cut, propagation cuts the nodes 4.6 times with unit cancellation and 1.24 times with failed literals.

## T18: ablation on the benchmark sets (4 November)

Setup:
- The 560 instances of T17 in 20 sets (`data/sets.csv`). Each run gets 60 s, and 10 runs share the machine at a time.
- AccuSolver stops at the limit itself (`--time-limit`, added for T18). `tools/run.py` passes the grid's timeout and kills a run only 10 s after it. A run that times out still reports its nodes, its progress (the share of the 2^n assignments it closed) and the best cost it found.
- Every configuration uses `--ls --value=jw` and branches in index order (T09 is open). A configuration is named after its UB mode: `units`, `subsets` or `failed`. "-cv" adds `--prune`, "-prop" adds `--prune --propagate`, and "-full" adds `--prune --propagate --sum-check`.
- Stage 1 (`tools/grids/t18_stage1.toml`, `results/t18_stage1.csv`) runs failed and failed-full on all 560 instances. Stage 2 (`tools/grids/t18_stage2.toml`, `results/t18_stage2.csv`) runs all nine configurations on the 216 instances that one of them solved (`run.py --solved-in results/t18_stage1.csv`).
- PAR-2 counts an unsolved run as 120 s. The common instances of a table are the ones that every configuration in it solved; nodes and search times are summed over them.
- Checks: both stages pass the runner's checks. All configurations agree on the cost of every solved instance, the 19 solved Biq Mac instances match their published optima, and no run that timed out reports a cost below the optimum.
- Repeatability: stage 2 repeats both configurations of stage 1. The node counts agree on all 410 repeated solved runs. On the 268 of them that searched for at least 1 s, the search time in stage 2 divided by the one in stage 1 has median 1.01, and 90% of the ratios lie between 0.94 and 1.09. Three runs that took 56–60 s in stage 1 timed out in stage 2.
- The tables, tests and checks come from the scripts `tools/analysis/t18_*.py`, run on the two CSV files.

### Stage 1: failed and failed-full on all 560 instances

"full better / worse" compares each instance with itself. The better configuration is the one that solved it; if both did, the faster one; if neither did, the one that closed more of the search space. p is the two-sided sign test on these counts; p ≤ 0.002 holds after a Bonferroni correction over the 20 sets. "C(v) share of the leaves" is the median share of failed-full's leaves that a constraint cut.

| set | instances | clauses / n | solved, failed / full | PAR-2 s, failed / full | C(v) share of the leaves | full better / worse | p |
|---|---:|---:|---:|---:|---:|---:|---:|
| gen-gnp-d4 | 10 | 2.1 | 9 / 10 | 131 / 1 | 61.9% | 10 / 0 | 0.002 |
| gen-gnp-d6 | 10 | 3.1 | 10 / 10 | 125 / 26 | 33.4% | 10 / 0 | 0.002 |
| gen-gnp-d10 | 10 | 5.0 | 10 / 10 | 66 / 30 | 15.6% | 10 / 0 | 0.002 |
| gen-gnp-d16 | 10 | 7.9 | 10 / 10 | 28 / 28 | 2.8% | 4 / 6 | 0.75 |
| gen-paper-unbiased | 10 | 28.8 | 10 / 10 | 75 / 85 | 1.0% | 0 / 10 | 0.002 |
| gen-paper-biased | 10 | 26.1 | 10 / 10 | 123 / 141 | 0.7% | 0 / 10 | 0.002 |
| gen-paper-random_support | 10 | 18.9 | 10 / 10 | 134 / 127 | 9.2% | 8 / 2 | 0.11 |
| gen-maxcut-reg3 | 10 | 3.0 | 10 / 10 | 51 / 50 | 17.2% | 7 / 3 | 0.34 |
| gen-maxcut-reg4 | 10 | 4.0 | 10 / 10 | 104 / 66 | 12.9% | 10 / 0 | 0.002 |
| gen-maxcut-sbm | 10 | 17.7 | 10 / 10 | 41 / 46 | 0.0% | 0 / 10 | 0.002 |
| borchers-2sat | 17 | 4.0 | 15 / 16 | 258 / 185 | 22.9% | 15 / 2 | 0.002 |
| borchers-3sat | 11 | 6.0 | 8 / 8 | 436 / 440 | 0.5% | 2 / 9 | 0.07 |
| borchers-w2sat | 17 | 4.0 | 15 / 16 | 273 / 155 | 17.4% | 14 / 3 | 0.01 |
| borchers-w3sat | 10 | 6.0 | 7 / 7 | 396 / 403 | 1.3% | 2 / 8 | 0.11 |
| mse-maxcut-bipartite | 100 | 9.0 | 0 / 0 | 12,000 / 12,000 | 2.0% | 87 / 13 | 1e-14 |
| mse-maxcut-dimacs | 62 | 27.6 | 20 / 21 | 5,223 / 5,196 | 0.0% | 11 / 51 | 3e-07 |
| mse-maxcut-random | 40 | 17.7 | 6 / 5 | 4,293 / 4,375 | 0.1% | 1 / 39 | 7e-11 |
| mse-maxcut-spinglass | 25 | 6.0 | 12 / 23 | 1,569 / 499 | 29.9% | 24 / 1 | 2e-06 |
| biqmac-rudy | 130 | 47.1 | 9 / 10 | 14,591 / 14,517 | 0.0% | 28 / 102 | 4e-11 |
| biqmac-ising | 48 | 94.7 | 7 / 9 | 5,044 / 4,801 | 34.5% | 31 / 0 | 9e-10 |
| all | 560 |  | 198 / 215 | 44,960 / 43,170 | 0.8% | 274 / 269 | 0.86 |

The instances that neither configuration solved, by the share of the search space each closed in 60 s. The median factor is the median ratio of failed-full's share to failed's.

| set | open in both | failed-full closed more / less | median factor | failed-full cost better / worse |
|---|---:|---:|---:|---:|
| borchers-2sat | 1 | 1 / 0 | 4.7 | 0 / 0 |
| borchers-3sat | 3 | 2 / 1 | 33 | 2 / 0 |
| borchers-w2sat | 1 | 1 / 0 | 3.7 | 1 / 0 |
| borchers-w3sat | 3 | 2 / 1 | 1.1 | 0 / 0 |
| mse-maxcut-bipartite | 100 | 87 / 13 | 1.5 | 13 / 0 |
| mse-maxcut-dimacs | 41 | 6 / 35 | 0.76 | 0 / 3 |
| mse-maxcut-random | 34 | 0 / 34 | 0.83 | 0 / 1 |
| mse-maxcut-spinglass | 2 | 2 / 0 | 2.7e8 | 2 / 0 |
| biqmac-rudy | 120 | 23 / 97 | 0.85 | 4 / 0 |
| biqmac-ising | 39 | 22 / 0 | 64 | 12 / 0 |

Summary:
- failed-full solves 215 of the 560 instances and failed 198. 18 instances are solved only with the constraints and one only without (exact McNemar test, p ≈ 1e-4). 14 of the 18 finish within 40 s, so timing noise does not explain them.
- The gains come from the sparse Max 2-SAT and Max-Cut sets (clauses/n up to 6) and from the Ising set: its toroidal grids are sparse, and the weights of its chains fall with distance (see the structure section below). There C(v) cuts 13–62% of the leaves. failed-full is better on all 10 instances of gnp d4, d6, d10 and Max-Cut reg4, on 15 of the 17 Borchers 2-SAT instances, on 24 of the 25 spin glasses and on 31 of the 48 Ising instances (worse on none). On the 100 bipartite instances, which neither solves, it closes more of the space on 87.
- On the paper's unbiased and biased classes and on the dense Max-Cut sets (sbm, dimacs, random, rudy), C(v) cuts at most 1% of the leaves. failed-full is slower on every instance of the paper's two classes and of sbm (median 11–13%), with at most 2.4% fewer nodes. On dimacs, random and rudy it closes 15–24% less of the space in 60 s (medians).
- The extra time is spent in the UB. On these dense sets the UB takes 11–27% more time per node (paper unbiased: 0.92 ms against 0.81 ms), and propagation takes almost none. The failed-literal probes assign literals in the same state that keeps the constraints' counters, so each probe also updates the counters, which the UB does not read. The profile at the end of this section confirms it. Stage 2 shows most of the cost with C(v) alone (paper unbiased: failed-cv 11% slower than failed, failed-full 16%), so it does not come from propagation; the sum check adds a few percent.
- Per instance, failed-full is better on 274 instances and worse on 269 (p = 0.86). On the 197 instances that both solved, its median search time is 0.95 of failed's (Wilcoxon signed-rank test on the log ratios, p ≈ 4e-6): the wins are large and the losses small.

### Stage 2: nine configurations on the 216 instances solved in stage 1

| configuration | solved of 216 | PAR-2 s |
|---|---:|---:|
| units | 54 | 20,070 |
| units-cv | 77 | 17,627 |
| units-prop | 90 | 16,183 |
| units-full | 93 | 15,901 |
| subsets | 164 | 7,890 |
| failed | 197 | 3,754 |
| failed-cv | 203 | 3,218 |
| failed-prop | 215 | 1,879 |
| failed-full | 213 | 2,041 |

The UB modes without the constraints (units / subsets / failed):

| set | solved | PAR-2 s | common | nodes on the common instances | search s on the common instances |
|---|---:|---:|---:|---:|---:|
| gen-gnp-d4 | 0 / 9 / 9 | 1,200 / 128 / 130 | 0 | – | – |
| gen-gnp-d6 | 0 / 10 / 10 | 1,200 / 86 / 129 | 0 | – | – |
| gen-gnp-d10 | 0 / 10 / 10 | 1,200 / 57 / 67 | 0 | – | – |
| gen-gnp-d16 | 4 / 10 / 10 | 842 / 46 / 27 | 4 | 856,974,852 / 42,912 / 9,570 | 121.9 / 3.7 / 2.3 |
| gen-paper-unbiased | 1 / 10 / 10 | 1,105 / 151 / 73 | 1 | 88,306,045 / 2,849 / 2,641 | 25.1 / 1.4 / 1.4 |
| gen-paper-biased | 2 / 9 / 10 | 1,045 / 251 / 117 | 2 | 282,075,194 / 20,026 / 5,470 | 84.6 / 9.6 / 4.0 |
| gen-paper-random_support | 0 / 10 / 10 | 1,200 / 142 / 126 | 0 | – | – |
| gen-maxcut-reg3 | 0 / 10 / 10 | 1,200 / 138 / 51 | 0 | – | – |
| gen-maxcut-reg4 | 0 / 9 / 10 | 1,200 / 302 / 104 | 0 | – | – |
| gen-maxcut-sbm | 0 / 0 / 10 | 1,200 / 1,200 / 41 | 0 | – | – |
| borchers-2sat | 9 / 15 / 15 | 870 / 137 / 139 | 9 | 208,560,625 / 27,301 / 17,157 | 29.5 / 1.7 / 1.8 |
| borchers-3sat | 6 / 8 / 8 | 325 / 79 / 78 | 6 | 398,277,288 / 464,962 / 85,898 | 85.0 / 16.0 / 9.4 |
| borchers-w2sat | 10 / 15 / 15 | 788 / 170 / 157 | 10 | 969,167,188 / 8,674 / 5,936 | 67.9 / 1.4 / 1.0 |
| borchers-w3sat | 6 / 7 / 7 | 169 / 50 / 38 | 6 | 196,197,788 / 162,664 / 42,318 | 48.6 / 20.9 / 13.0 |
| mse-maxcut-dimacs | 15 / 15 / 20 | 887 / 915 / 315 | 14 | 489,566,318 / 865,366 / 68,874 | 136.8 / 180.2 / 39.7 |
| mse-maxcut-random | 0 / 0 / 5 | 720 / 720 / 281 | 0 | – | – |
| mse-maxcut-spinglass | 1 / 11 / 12 | 2,640 / 1,575 / 1,329 | 1 | 25,155 / 107 / 11 | 0.0 / 0.0 / 0.0 |
| biqmac-rudy | 0 / 4 / 9 | 1,200 / 895 / 192 | 0 | – | – |
| biqmac-ising | 0 / 2 / 7 | 1,080 / 848 / 360 | 0 | – | – |
| all | 54 / 164 / 197 | 20,070 / 7,890 / 3,754 | 53 | 3,489,150,453 / 1,594,861 / 237,875 | 599.3 / 234.8 / 72.6 |

Failed literals with the constraints (failed / failed-cv / failed-prop / failed-full):

| set | solved | PAR-2 s | common | nodes on the common instances | search s on the common instances |
|---|---:|---:|---:|---:|---:|
| gen-gnp-d4 | 9 / 10 / 10 / 10 | 130 / 4 / 1 / 1 | 9 | 965,331 / 106,367 / 28,925 / 28,925 | 10.3 / 1.9 / 0.5 / 0.5 |
| gen-gnp-d6 | 10 / 10 / 10 / 10 | 129 / 73 / 27 / 27 | 10 | 2,760,166 / 1,376,542 / 429,360 / 429,346 | 128.7 / 73.0 / 26.7 / 27.2 |
| gen-gnp-d10 | 10 / 10 / 10 / 10 | 67 / 56 / 30 / 31 | 10 | 659,220 / 525,510 / 265,436 / 265,430 | 66.9 / 56.3 / 30.0 / 30.6 |
| gen-gnp-d16 | 10 / 10 / 10 / 10 | 27 / 30 / 27 / 27 | 10 | 137,854 / 136,566 / 122,640 / 122,596 | 27.3 / 30.0 / 26.9 / 27.3 |
| gen-paper-unbiased | 10 / 10 / 10 / 10 | 73 / 81 / 81 / 84 | 10 | 94,044 / 93,986 / 93,622 / 93,598 | 72.5 / 80.4 / 80.6 / 84.1 |
| gen-paper-biased | 10 / 10 / 10 / 10 | 117 / 132 / 132 / 135 | 10 | 190,948 / 190,908 / 190,134 / 189,904 | 116.8 / 131.6 / 131.4 / 135.3 |
| gen-paper-random_support | 10 / 10 / 10 / 10 | 126 / 130 / 119 / 121 | 10 | 326,878 / 314,288 / 291,872 / 291,852 | 126.1 / 129.4 / 118.5 / 120.9 |
| gen-maxcut-reg3 | 10 / 10 / 10 / 10 | 51 / 52 / 49 / 50 | 10 | 150,858 / 150,566 / 140,734 / 140,734 | 50.8 / 51.9 / 49.0 / 49.7 |
| gen-maxcut-reg4 | 10 / 10 / 10 / 10 | 104 / 102 / 64 / 66 | 10 | 514,512 / 445,740 / 262,268 / 262,268 | 103.5 / 101.5 / 64.1 / 65.6 |
| gen-maxcut-sbm | 10 / 10 / 10 / 10 | 41 / 46 / 46 / 47 | 10 | 8,258 / 8,258 / 8,258 / 8,258 | 40.9 / 45.4 / 46.0 / 46.6 |
| borchers-2sat | 15 / 15 / 16 / 16 | 139 / 135 / 68 / 69 | 15 | 183,227 / 125,207 / 73,671 / 73,669 | 19.3 / 14.9 / 8.5 / 8.7 |
| borchers-3sat | 8 / 8 / 8 / 8 | 78 / 92 / 82 / 82 | 8 | 861,694 / 853,150 / 751,190 / 751,190 | 77.7 / 91.7 / 81.7 / 81.8 |
| borchers-w2sat | 15 / 16 / 16 / 16 | 157 / 70 / 39 / 39 | 15 | 280,625 / 100,453 / 52,951 / 52,951 | 36.5 / 23.1 / 10.9 / 10.8 |
| borchers-w3sat | 7 / 7 / 7 / 7 | 38 / 45 / 45 / 45 | 7 | 182,077 / 182,019 / 176,455 / 176,455 | 38.4 / 45.2 / 44.7 / 44.8 |
| mse-maxcut-dimacs | 20 / 20 / 21 / 20 | 315 / 353 / 281 / 356 | 20 | 334,868 / 334,746 / 319,914 / 318,596 | 194.3 / 233.1 / 222.6 / 235.7 |
| mse-maxcut-random | 5 / 4 / 5 / 5 | 281 / 362 / 295 / 300 | 4 | 162,152 / 162,132 / 159,012 / 159,012 | 105.2 / 121.5 / 119.0 / 122.8 |
| mse-maxcut-spinglass | 12 / 15 / 23 / 22 | 1,329 / 1,073 / 262 / 323 | 12 | 74,580 / 45,346 / 14,932 / 14,932 | 8.7 / 5.1 / 1.5 / 1.5 |
| biqmac-rudy | 9 / 10 / 10 / 10 | 192 / 138 / 116 / 119 | 9 | 168,415 / 164,365 / 132,705 / 132,705 | 72.2 / 78.7 / 62.9 / 65.1 |
| biqmac-ising | 7 / 8 / 9 / 9 | 360 / 244 / 117 / 118 | 7 | 216,425 / 175,443 / 124,105 / 124,105 | 119.8 / 77.7 / 47.3 / 47.7 |
| all | 197 / 203 / 215 / 213 | 3,754 / 3,218 / 1,879 / 2,041 | 196 | 8,272,132 / 5,491,592 / 3,638,184 / 3,636,526 | 1415.9 / 1392.3 / 1172.6 / 1206.7 |

Unit cancellation with the constraints. Few instances are common to these four configurations, so the table compares closed shares instead: on the instances that units and units-full both left open, and, for the sum check, on those that units-prop and units-full both left open.

| set | solved, units / -cv / -prop / -full | open in both: units-full closed more / less | median factor | the sum check: -full ÷ -prop, median factor |
|---|---:|---:|---:|---:|
| gen-gnp-d4 | 0 / 1 / 9 / 9 | 1 / 0 | 1.9e13 | 0.86 |
| gen-gnp-d6 | 0 / 0 / 1 / 1 | 9 / 0 | 1.8e9 | 0.91 |
| gen-gnp-d10 | 0 / 0 / 4 / 4 | 6 / 0 | 2.2e3 | 0.96 |
| gen-gnp-d16 | 4 / 5 / 6 / 6 | 4 / 0 | 7.2 | 1.7 |
| gen-paper-unbiased | 1 / 1 / 1 / 2 | 7 / 1 | 2.4 | 2.4 |
| gen-paper-biased | 2 / 4 / 2 / 4 | 5 / 1 | 2.3 | 2.3 |
| gen-paper-random_support | 0 / 0 / 0 / 0 | 10 / 0 | 36 | 1.4 |
| gen-maxcut-reg3 | 0 / 0 / 0 / 0 | 10 / 0 | 588 | 0.95 |
| gen-maxcut-reg4 | 0 / 0 / 0 / 0 | 10 / 0 | 1.2e9 | 0.93 |
| gen-maxcut-sbm | 0 / 0 / 0 / 0 | 2 / 8 | 0.67 | 0.89 |
| borchers-2sat | 9 / 12 / 13 / 13 | 3 / 0 | 7.3e5 | 0.87 |
| borchers-3sat | 6 / 6 / 5 / 5 | 2 / 0 | 37 | 0.93 |
| borchers-w2sat | 10 / 10 / 12 / 12 | 4 / 0 | 8.6e3 | 0.94 |
| borchers-w3sat | 6 / 5 / 5 / 5 | 1 / 0 | 11 | 0.92 |
| mse-maxcut-dimacs | 15 / 19 / 18 / 18 | 0 / 2 | 0.73 | 0.93 |
| mse-maxcut-random | 0 / 0 / 0 / 0 | 6 / 0 | 3.2 | 0.94 |
| mse-maxcut-spinglass | 1 / 12 / 12 / 12 | 11 / 0 | 1.9e12 | 0.95 |
| biqmac-rudy | 0 / 0 / 0 / 0 | 10 / 0 | 79 | 0.92 |
| biqmac-ising | 0 / 2 / 2 / 2 | 7 / 0 | 1.3e7 | 0.92 |

The constraints under each UB (units-full / failed-full): the share of the leaves that C(v) or the sum check cut, and the prunes and forced literals per C(v), as medians per set. Most units-full runs time out, so their numbers cover the part of the tree that they reached in 60 s.

| set | instances | C(v) share of the leaves, units-full / failed-full | sum check share of the leaves | prunes per C(v) | forced literals per C(v) |
|---|---:|---:|---:|---:|---:|
| gen-gnp-d4 | 10 | 63.5% / 61.9% | 0.0% / 0.0% | 0.64 / 0.62 | 1.38 / 0.94 |
| gen-gnp-d6 | 10 | 52.0% / 33.4% | 0.0% / 0.0% | 0.52 / 0.33 | 2.51 / 1.73 |
| gen-gnp-d10 | 10 | 61.4% / 15.6% | 0.8% / 0.0% | 0.61 / 0.16 | 6.12 / 1.68 |
| gen-gnp-d16 | 10 | 56.2% / 2.8% | 11.7% / 0.2% | 0.56 / 0.03 | 5.48 / 0.83 |
| gen-paper-unbiased | 10 | 46.7% / 1.0% | 22.0% / 0.4% | 0.47 / 0.01 | 4.52 / 0.14 |
| gen-paper-biased | 10 | 48.5% / 0.7% | 22.3% / 0.3% | 0.48 / 0.01 | 4.36 / 0.19 |
| gen-paper-random_support | 10 | 71.0% / 9.2% | 7.0% / 0.1% | 0.71 / 0.09 | 6.28 / 0.72 |
| gen-maxcut-reg3 | 10 | 34.8% / 17.2% | 0.0% / 0.0% | 0.35 / 0.17 | 1.09 / 0.52 |
| gen-maxcut-reg4 | 10 | 60.3% / 12.9% | 0.0% / 0.0% | 0.60 / 0.13 | 1.13 / 1.33 |
| gen-maxcut-sbm | 10 | 0.4% / 0.0% | 0.0% / 0.0% | 0.00 / 0.00 | 0.46 / 0.00 |
| borchers-2sat | 16 | 58.8% / 26.2% | 0.1% / 0.0% | 0.59 / 0.26 | 3.44 / 1.20 |
| borchers-3sat | 8 | 26.5% / 0.5% | 0.0% / 0.0% | 0.26 / 0.01 | 2.76 / 0.07 |
| borchers-w2sat | 16 | 43.1% / 26.8% | 0.0% / 0.0% | 0.43 / 0.27 | 2.31 / 0.98 |
| borchers-w3sat | 7 | 20.1% / 1.3% | 0.0% / 0.0% | 0.20 / 0.01 | 2.29 / 0.15 |
| mse-maxcut-dimacs | 21 | 32.4% / 0.2% | 0.3% / 0.0% | 0.32 / 0.00 | 2.68 / 0.10 |
| mse-maxcut-random | 6 | 45.5% / 0.3% | 0.8% / 0.0% | 0.46 / 0.00 | 4.95 / 0.19 |
| mse-maxcut-spinglass | 23 | 45.0% / 29.8% | 0.0% / 0.0% | 0.45 / 0.30 | 1.67 / 2.25 |
| biqmac-rudy | 10 | 32.2% / 2.7% | 0.0% / 0.0% | 0.32 / 0.03 | 4.15 / 0.65 |
| biqmac-ising | 9 | 38.1% / 44.8% | 0.0% / 0.0% | 0.38 / 0.45 | 0.96 / 0.85 |

Summary:
- Failed literals are the clear choice for the UB, and they are now the default (`--ub=failed`). They solve 197 of the 216 instances, against 164 with subsets and 54 with unit cancellation, with PAR-2 3,754 s against 7,890 s and 20,070 s. Subsets are faster only on gnp d6 and d10 (PAR-2 86 against 129 s, and 57 against 67 s).
- The best configuration is failed-prop. It solves 215 of the 216 instances and halves PAR-2 against failed (1,879 s against 3,754 s). C(v) alone (failed-cv) solves 203; propagation brings the main gain. With failed literals, the sum check removes 0.05% of the nodes on the common instances and costs about 3% time. failed-full's two timeouts more than failed-prop are runs that took 56–60 s in stage 1.
- With unit cancellation, the constraints help on almost every set, the dense ones included: units-full closes 2.3–2.4 times as much of the space as units on the paper's classes, and 79 times as much on rudy (medians). On the paper's classes the sum check alone gives a factor of 2.3–2.4 (units-full against units-prop). It also helps on gnp d16 and random_support, and costs 4–14% of the closed share on the other sets.
- With failed literals, almost nothing of this remains on the dense sets: under 1% fewer nodes on the paper's classes. So on these instances the failed-literal UB already prunes nearly all the subtrees that the constraints cut.
- The leaves show the same. On the eight dense sets other than sbm and random_support (effective degree 16 or more, see the structure section), C(v) cuts 20–56% of the leaves under unit cancellation, with 0.20–0.56 prunes per constraint, about as much as on the sparse sets (35–64% at effective degree at most 10). Under failed literals it cuts 0.2–2.8%, with at most 0.03 prunes per constraint. The sum check cuts 22% of the leaves on the paper's classes under unit cancellation and 0.3–0.4% under failed literals. So on these sets the constraints are not too loose: the failed-literal UB makes them redundant. Stage 2 has no run of subsets with the constraints, so it does not show whether the inconsistent subsets alone would do the same. On sbm, C(v) cuts 0.4% of the leaves even under unit cancellation, so there it is too loose. On random_support it keeps 9.2% under failed literals.

### Structure: where C(v) prunes

The gains in stage 1 largely follow one structural quantity of the formula, computed from the instance files without new runs. For a variable v and a neighbor u, let W(v, u) be the total weight of the soft clauses that contain both (no instance has hard clauses). The effective degree of v is (Σ_u W(v, u))² / Σ_u W(v, u)². It counts the neighbors by their share of v's weight, and equals their number when the weights are equal. An instance's degree is the median over its variables that have a neighbor; "neighbors" is the plain count, taken the same way. The sets are sorted by the effective degree, and the last two columns are from stage 1.

| set | instances | neighbors | effective degree | C(v) share of the leaves | full better / worse |
|---|---:|---:|---:|---:|---:|
| biqmac-ising | 48 | 95 | 2.9 | 34.5% | 31 / 0 |
| gen-maxcut-reg3 | 10 | 3 | 3.0 | 17.2% | 7 / 3 |
| gen-gnp-d4 | 10 | 4 | 4.0 | 61.9% | 10 / 0 |
| gen-maxcut-reg4 | 10 | 4 | 4.0 | 12.9% | 10 / 0 |
| mse-maxcut-spinglass | 25 | 6 | 6.0 | 29.9% | 24 / 1 |
| gen-gnp-d6 | 10 | 6 | 6.0 | 33.4% | 10 / 0 |
| borchers-w2sat | 17 | 8 | 6.3 | 17.4% | 14 / 3 |
| borchers-2sat | 17 | 8 | 7.4 | 22.9% | 15 / 2 |
| mse-maxcut-bipartite | 100 | 9 | 9.0 | 2.0% | 87 / 13 |
| gen-gnp-d10 | 10 | 10 | 10.0 | 15.6% | 10 / 0 |
| gen-gnp-d16 | 10 | 16 | 16.0 | 2.8% | 4 / 6 |
| mse-maxcut-random | 40 | 18 | 17.5 | 0.1% | 1 / 39 |
| gen-maxcut-sbm | 10 | 18 | 18.0 | 0.0% | 0 / 10 |
| gen-paper-random_support | 10 | 24 | 20.2 | 9.2% | 8 / 2 |
| borchers-w3sat | 10 | 28 | 20.5 | 1.3% | 2 / 8 |
| borchers-3sat | 11 | 28 | 24.4 | 0.5% | 2 / 9 |
| mse-maxcut-dimacs | 62 | 28 | 28.0 | 0.0% | 11 / 51 |
| gen-paper-biased | 10 | 34 | 29.2 | 0.7% | 0 / 10 |
| gen-paper-unbiased | 10 | 37 | 31.2 | 1.0% | 0 / 10 |
| biqmac-rudy | 130 | 47 | 38.9 | 0.0% | 28 / 102 |

Per instance:

| degree | instances, effective | full better / worse | instances, plain | full better / worse |
|---|---:|---:|---:|---:|
| at most 10 | 295 | 245 / 33 | 262 | 230 / 32 |
| between 10 and 16 | 24 | 8 / 16 | 25 | 10 / 15 |
| 16 or more | 241 | 21 / 220 | 273 | 34 / 222 |

Summary:
- The effective degree separates the instances on which the constraints help from those on which they hurt. At most 10, failed-full is better on 245 instances and worse on 33; from 16 on, it is better on 21 and worse on 220. For a random instance on which failed-full is worse and one on which it is better, the worse one has the larger effective degree with probability 0.92, and the larger plain degree with probability 0.87. The least number of a variable's heaviest neighbors that carry half its weight separates them as well (0.92).
- The difference from the plain count comes mostly from the 30 Ising chains. They have 91–232 neighbors per variable, but their weights fall with distance, which leaves 2.3–3.2 effective neighbors. On the 13 chains where the search closes any of the space in 60 s, C(v) cuts 33–49% of the leaves and failed-full closes more on all 13. On the other 17, both runs get through at most 211 nodes in 60 s and close nothing, so they tie. The case for the weighted count over the plain one therefore rests on these 13 chains. The other 18 Ising instances are toroidal grids with 4–6 neighbors, and failed-full is better on all of them.
- Counting neighbors rather than clauses also takes clause length into account. The Borchers 3-SAT sets have 6 clauses per variable, as many as the spin glasses, but 28 neighbors (20.5 and 24.4 effective), and they behave like the dense sets.
- From 16 on, C(v) cuts at most 2.8% of the leaves in every set but random_support (medians per set), so the losses there come from the overhead described in stage 1. How much it prunes depends on more than the degree: over all instances, the rank correlation of the C(v) share with the effective degree is −0.65, the same as with the plain count.
- Exceptions: on random_support (effective degree 20.2), C(v) cuts 9.2% of the leaves and failed-full is better on 8 of the 10 instances; the reason is open. gnp d16 lies on the boundary (15–17, with 4 better and 6 worse).
- The effective degree can also be computed per variable in the residual formula at a node, so it is a candidate test for when to add C(v).

### Profile: why the constraints slow down the dense instances

Four instances were profiled under failed, failed-cv and failed-full: the paper's unbiased s1, sbm s1 and DIMACS sanr400, which are dense and slower with the constraints, and gnp d10 s1 as a sparse control. `/usr/bin/sample` took a sample every millisecond of a Release build with debug information (`tools/analysis/t18_profile.py`). Each sample carries the source line of its program counter, and inlined code keeps the lines of the function it came from, so the samples split into the parts of the search even where the counter updates are inlined (`t18_profile_parts.py`). A build without automatic inlining (`-fno-inline-functions`) serves as a cross-check. Instructions, cycles and peak memory come from `/usr/bin/time -l` on the normal Release build (`t18_counters.py`).

Hardware counters, relative to failed:

| instance | cycles per node, failed-cv / full | instructions per node, failed-cv / full | instructions per cycle, failed / failed-cv / full | nodes, failed-cv / full | cycles of the run, failed-cv / full |
|---|---:|---:|---:|---:|---:|
| paper unbiased s1 | +11% / +12% | +16% / +20% | 3.35 / 3.51 / 3.60 | −0.3% / −2.4% | +11% / +10% |
| sbm s1 | +10% / +12% | +10% / +12% | 3.56 / 3.56 / 3.55 | 0 / 0 | +10% / +12% |
| DIMACS sanr400 | +17% / +23% | +25% / +35% | 3.47 / 3.70 / 3.79 | 0 / 0 | +17% / +23% |
| gnp d10 s1 | +6% / +15% | +9% / +16% | 3.54 / 3.64 / 3.58 | −22% / −66% | −18% / −61% |

The profile, in microseconds per node:

| instance | failed | failed-cv: extra | of which counter updates in the UB probes | of which creating C(v) | failed-full: propagation and sum check |
|---|---:|---:|---:|---:|---:|
| paper unbiased s1 | 721 | +69 | +76 | +0.3 | 1.7 |
| sbm s1 | 4,620 | +541 | +265 | 0.0 | 18.7 |
| DIMACS sanr400 | 523 | +101 | +86 | +0.2 | 10.4 |
| gnp d10 s1 | 79 | +6.3 | +6.2 | +0.1 | 0.3 |

Summary:
- The constraints make a node 6–17% more expensive in cycles with C(v) alone, and 12–23% with propagation and the sum check, on the sparse control as on the dense instances.
- The cost is the counter updates in the failed-literal probes. At every node the UB tries each free variable with unit propagation and undoes it again. Each assignment and each undo also updates the constraints that have a term on the clauses it touches, although the UB never reads them. These updates take all of the extra time on the unbiased instance (the other parts move by a few microseconds), 86 of the 101 µs on sanr400 and 6.2 of the 6.3 µs on gnp d10. On sbm the other half falls on other lines of the same loops; in the build without automatic inlining, the counter updates take all of it (529 µs against 510 µs extra).
- Creating C(v) costs at most 0.6 µs per node, and the counter updates on the search path itself at most 0.1 µs. Propagation and the sum check cost at most 19 µs per node, at most 2% of a node's time.
- There is no cache effect. Peak memory grows by at most 0.1 MB with the constraints (1.4–2.2 MB in all runs), and the instructions per cycle stay the same or rise, so the extra cycles are extra instructions.
- The search trees are the same on the dense instances, so they lose per node, not by searching more. On gnp d10 a similar cost per node buys 22% fewer nodes with C(v) alone, and 66% fewer with propagation and the sum check.
- In stage 1, C(v) is added on every branch to the nonpreferred value; no constraint was skipped. On the paper's two classes and the dense Max-Cut sets it acts almost never: the medians per set are 0.00–0.01 prunes and 0.00–0.19 forced literals per constraint. On the sparse Max 2-SAT and Max-Cut sets and on Ising they are 0.13–0.62 prunes and 0.52–2.23 forced literals.
- Two remedies follow. The UB could leave the counters alone, since it undoes its assignments before the node continues; that removes the cost on every instance. Or C(v) could be left out where it cannot act, for example by the effective degree; that removes the cost wherever it is left out.

## C10: how the constraints change MaxCDCL's search (7 November)

The pilot of C04 step 4 (60 s, one run per instance with the default seed) showed losses with 1.5–1.6 times the conflicts. In MaxCDCL a cut also changes the path of the rest of the run: the activities, the saved phases, the learned clauses, the restarts, the random draws and the sequence of solutions (`PLAN.md`, C10). Step 1 asks how much of the difference is the random variation of the search.

The fork ran without and with `-acdc-fixed`, each with the seeds 1–10 (`-rnd-seed`), on the pilot's three largest losses and three largest gains: 120 runs, all of which found the optimum, with 4 parallel jobs (`tools/grids/c10_seeds.toml`, `results/c10_seeds.csv`, table from `tools/analysis/c10_seeds.py`). Medians over the seeds, the spread as max/min over the seeds, the ratio with/without of the medians, the share of the 100 seed pairs in which the run with the constraints is lower, the Mann–Whitney p-value, and the ratio of the pilot's single runs:

| instance | measure | without: median (spread) | with: median (spread) | with / without | P(with < without) | p | pilot |
|---|---|---:|---:|---:|---:|---:|---:|
| pm1s_80.1 | conflicts | 6,195 (1.88×) | 6,744 (2.25×) | 1.09 | 0.45 | 0.734 | 1.63 |
| pm1s_80.1 | time | 2.4 s (2.67×) | 3.5 s (2.59×) | 1.49 | 0.24 | 0.054 | 2.45 |
| gnp-d16_s9 | conflicts | 8,472 (1.50×) | 9,490 (1.72×) | 1.12 | 0.37 | 0.345 | 1.51 |
| gnp-d16_s9 | time | 2.9 s (1.59×) | 4.2 s (1.67×) | 1.46 | 0.06 | 0.001 | 2.49 |
| maxcut-reg3_s5 | conflicts | 48,317 (3.04×) | 45,676 (1.53×) | 0.95 | 0.53 | 0.850 | 1.57 |
| maxcut-reg3_s5 | time | 10.9 s (4.03×) | 11.7 s (1.81×) | 1.07 | 0.41 | 0.521 | 1.82 |
| maxcut-reg4_s10 | conflicts | 41,412 (3.95×) | 16,680 (1.82×) | 0.40 | 0.99 | 0.000 | 0.14 |
| maxcut-reg4_s10 | time | 8.6 s (5.70×) | 4.0 s (2.29×) | 0.46 | 0.92 | 0.002 | 0.10 |
| maxcut-reg4_s4 | conflicts | 40,246 (2.02×) | 15,626 (2.10×) | 0.39 | 1.00 | 0.000 | 0.22 |
| maxcut-reg4_s4 | time | 8.7 s (2.49×) | 3.6 s (2.65×) | 0.42 | 0.96 | 0.001 | 0.19 |
| maxcut-reg4_s7 | conflicts | 113,773 (4.19×) | 34,469 (1.88×) | 0.30 | 1.00 | 0.000 | 0.25 |
| maxcut-reg4_s7 | time | 33.9 s (6.55×) | 10.7 s (2.17×) | 0.32 | 1.00 | 0.000 | 0.25 |

- The search alone varies a lot: over the seeds, the plain fork's conflicts vary by a factor 1.5–4.2 per instance and its time by 1.6–6.6. One run per instance cannot measure the effect of the constraints; the pilot's ratios were off in both directions. Comparisons from now on run several seeds per instance.
- The pilot's losses in conflicts were noise: 0.95–1.12 over the seeds, p 0.35–0.85.
- Their losses in time are real, but come from a higher time per conflict, not from more search: a conflict takes 1.30 times as long with the constraints on gnp-d16_s9 (334 against 434 µs, medians over the seeds) and 1.35 times on pm1s_80.1 (387 against 524 µs), and 1.02–1.11 times on the regular Max-Cut graphs.
- Where this time goes is open. The constraints are checked only 4–9 times per conflict, and a check reads at most 17 terms, while MaxCDCL's lookahead makes 2,500–8,000 propagations per conflict and the main search about 50. So the checks cannot explain up to 137 µs more per conflict. Each forced literal and each conflict of a constraint adds a clause: 1.9 per conflict on gnp-d16_s9, on top of MaxCDCL's one learned clause, which enlarges the clause database that every propagation, the lookahead's included, has to scan. But on pm1s_80.1 it is only 0.3 per conflict, so this is not the whole story. A profile, as in T18, would show it.
- The gains on 4-regular Max-Cut are real: 0.30–0.40 of the conflicts and 0.32–0.46 of the time, smaller than the pilot suggested, and the run with the constraints is lower in 99–100% of the seed pairs.
- With the constraints, the spread over the seeds is smaller on the Max-Cut graphs (reg4_s7: 4.2 without, 1.9 with).

C10 closed after step 1 (the user, 7 November). Step 3, which channel causes the extra search, was dropped, since the extra search was noise. The shadow mode of step 2, how much of a gain the cuts alone give on the plain search's path, stays as an optional later step.

## C11: where the time per conflict goes (8 November)

C10 found that with the constraints a conflict takes 1.30 times as long on gnp-d16_s9 and 1.35 times on pm1s_80.1 (medians over 10 seeds), and 1.02–1.11 times on the regular Max-Cut graphs. The time per conflict is the run's time divided by its conflicts, so it covers everything between two conflicts.

The profiles: macOS `sample` every millisecond, attached 0.5 s after the start, one run at a time; the fork without and with `-acdc-fixed`, seeds 1–3, on gnp-d16_s9, pm1s_80.1 and, as a control, maxcut-reg4_s4 (`tools/analysis/c11_profile.py`; the raw reports are in `results/raw/c11_profile/`, which git ignores). CPU time per conflict by part of the search, medians over the seeds, without → with:

| part | gnp-d16_s9 | pm1s_80.1 | maxcut-reg4_s4 |
|---|---:|---:|---:|
| total | 343 → 468 µs | 408 → 503 µs | 233 → 244 µs |
| MaxCDCL's lookahead | 334 → 440 | 400 → 493 | 220 → 233 |
| our constraints' own code | 0 → 1 | 0 → 1 | 0 → 0 |
| clause database | 0 → 6 | 0 → 1 | 1 → 1 |
| everything else | 9 → 21 | 8 → 9 | 12 → 10 |

- The lookahead, MaxCDCL's bound computation, takes 94–98% of the time per conflict without the constraints, and nearly all of the extra time with them. The constraints' own checks cost about 1 µs per conflict.
- On gnp-d16_s9 the lookahead makes 11% fewer propagations per conflict (5,415 → 4,818), but each takes about 1.5 times as long. MaxCDCL's counter of the lookahead's propagation work (`lk_ticks`: the watch-list entries visited and the clause literals scanned) shows 4 times as much work per propagation (3.0 → 12.1, medians over the 10 seeds of C10), at a lower time per unit (19.6 → 7.7 ns): the extra steps are cheap ones, and there is no sign of a cache problem. By the profiled source lines, about 60% of the extra time is spent scanning clauses for a new literal to watch and 40% visiting the watchers and loading their clauses.
- The cause: for every literal it forces and every conflict it finds, the fork writes a reason or conflict clause and stores it in MaxCDCL's clause database like a learned clause, 1.94 per conflict on gnp-d16_s9 against MaxCDCL's one learned clause. The lookahead's propagation then visits and scans these clauses. MaxCDCL also picks them for simplification (vivification of the most active learned clauses, chosen by the clause activity that the fork raises at creation): 7.0 µs per conflict on gnp-d16_s9 against 0.04 without.
- On pm1s_80.1, with only 0.31 of our clauses per conflict, the lookahead does more work per conflict instead: 19% more propagations, and 55 µs more per conflict in `pickAuxiVar`, where it takes the next soft-clause variable to test from a heap and discards those already assigned or locked. Why the constraints make it discard more is open. So a conflict is not a fixed unit of work: the constraints also change which conflicts happen.
- Shorter reasons would help little here: with equal term weights, the reason for a forced literal needs every true term, and only conflict clauses can be shortened (6% of our clauses on gnp-d16_s9).
- The fix is ticket C12: the reasons are written only for the conflict analysis and never stored as clauses that MaxCDCL propagates.

C11 closed (8 November).
