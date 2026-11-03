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
