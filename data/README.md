# Datasets

This file plans the instance sets for experiments with the pruning constraints. For each set, the file records where to get it, what it contains, and how close it is to Max 2-SAT. Links and sizes were checked on 2026-10-28. The sizes come from directory listings, HTTP headers, or the papers. Step 1 of the downloads was done on 2026-11-03; Section 5 lists what is in place. Section 6 counts hard and soft clauses in the MaxSAT collection.

## Storage

Download each set into the subfolder of `data/` named in the last column of the tables, for example `data/biqmac/`.

Git ignores these subfolders (see `.gitignore`), because GitHub rejects files over 100 MB and the MaxSAT collection alone has 59 GB. Git commits only the files directly in `data/` with the extensions `.md`, `.py`, `.sh` and `.csv`: this file, conversion scripts and extracted statistics.

## Formats

- **WCNF** (MaxSAT Evaluations).
  - Since 2022, a hard clause is a line `h l1 ... lk 0`, and a soft clause is a line `w l1 ... lk 0` with weight `w`.
  - Older files start with `p wcnf n m top`, and every clause line starts with its weight. Clauses of weight `top` are hard.
- **Edge lists** (Max-Cut: Biq Mac, Gset, rudy). The first line is `n m`, followed by one line `i j w` per edge.
- **WCSP** (protein design). These are cost function networks in the format of toulbar2. Converters come with the data.
- **From Max-Cut to Max 2-SAT.**
  - An edge {i, j} of weight w > 0 becomes the clauses (x<sub>i</sub> ∨ x<sub>j</sub>) and (¬x<sub>i</sub> ∨ ¬x<sub>j</sub>), each of weight w.
  - An edge of weight w < 0 becomes the clauses (x<sub>i</sub> ∨ ¬x<sub>j</sub>) and (¬x<sub>i</sub> ∨ x<sub>j</sub>), each of weight |w|.
  - The satisfied weight is then the weight of the cut plus a constant.
  - An external field h<sub>i</sub> becomes a unit clause of weight |h<sub>i</sub>|: x<sub>i</sub> or ¬x<sub>i</sub>, depending on the sign of h<sub>i</sub>.

## 1. Applications in the natural sciences

These are the applications cited in the conclusion of the paper.

### Spin glasses (statistical physics)

Ground states of Ising spin glasses are maximum cuts. After the conversion above, these instances are weighted Max 2-SAT.

| Set | Content | Size | Download | Folder |
|---|---|---|---|---|
| Biq Mac, physics instances of Liers | 2D toroidal grids with Gaussian couplings (100–400 spins). 3D toroidal grids (125–343 spins). 1D chains with long-range couplings (`ising2.5`, `ising3.0`; 100–300 spins), which are dense. Three instances per size. Optimal values are in [biqmaclib.pdf](https://biqmac.aau.at/biqmaclib.pdf) | 2.2 MB | [ising_all.tar.gz](https://biqmac.aau.at/library/tar_files/ising_all.tar.gz) | `biqmac/` |
| MaxSAT Evaluation 2016, spin glasses | Five instances, `t3pm3-5555.spn` … `t7pm3-9999.spn`, already in Max 2-SAT form (crafted track, family `maxcut`) | – | Probably in the MaxSAT Lib family [maxcut](http://www.cs.toronto.edu/maxsat-lib/maxsat-instances/downloads/unweighted/maxcut.zip) (0.8 MB). Otherwise, find them in `meta.db` (Section 2) | `mse/` |
| DIMACS Challenge 7, torus set | 3D toroidal grids with ±1 couplings (`toruspm-8-50`, `toruspm3-15-50`) and with Gaussian couplings (`torusg3-8`, `torusg3-15`), 512 and 3,375 spins. The set has graph files and a Matlab converter. Its listed values are SDP bounds, not cuts | – | [vsdp/DIMACS](https://github.com/vsdp/DIMACS), a mirror of the DIMACS archive | `dimacs/` |
| Jünger et al. (2019), quantum-annealer benchmark | 1,445 Ising instances on Chimera graphs, up to 2,032 nodes | – | The link in the paper is dead (404, not archived). Ask the authors | – |
| rudy generator (Rinaldi) | Random, planar and toroidal graphs with random weights, so new spin glasses of any size | 18 KB | [rudy.tar.gz](http://www-user.tu-chemnitz.de/~helmberg/rudy.tar.gz) | `generators/` |

### Materials science: alloys

| Set | Content | Size | Download | Folder |
|---|---|---|---|---|
| `generalized-ising` (MSE 2017, W. Huang) | Ground states of a cluster expansion fitted to DFT energies of Li<sub>x</sub>Fe<sub>1−x</sub>O on a 5×5×5 grid. About 100 cluster types (pairs, triplets, quadruplets), so the clauses are weighted and short. [Description](http://hdl.handle.net/10138/228949), p. 33 | 5.0 MB | [generalized-ising_wt.zip](http://www.cs.toronto.edu/maxsat-lib/maxsat-instances/downloads/weighted/generalized-ising_wt.zip) | `mse/` |
| maxsat-ising (Huang, Kitchaev) | Ground-state solver that builds MaxSAT instances from a cluster expansion. It includes two example expansions, one with pair terms only. Needs Gurobi and GCC 4.8 | – | [dkitch/maxsat-ising](https://github.com/dkitch/maxsat-ising) | `generators/` |

### Protein design

| Set | Content | Size | Download | Folder |
|---|---|---|---|---|
| CPD-AIJ (Allouche et al.) | 47 designs with 11–120 residues and up to 198 rotamers per residue, in WCSP format. Pairwise energies give 2-clauses. Choosing one rotamer per residue gives hard constraints. Scripts convert to MaxSAT (`wcsp2sat.py`, `wcsp2sat-support.py`), binary quadratic (`wcsp2biq.cc`) and ILP formats | 1.7 GB; single files up to 177 MB (xz) | [CPD-AIJ](https://web-genobioinfo.toulouse.inrae.fr/~tschiex/CPD-AIJ/) | `cpd/` |

### Biology

| Set | Content | Size | Download | Folder |
|---|---|---|---|---|
| Single-cell tumor phylogeny (MSE 2020; Rashidi Mehrabadi, Malikić, Sahinalp, the authors of PhISCS) | 400 simulated instances with 50–500 cells and 50–300 mutations. Soft unit clauses model sequencing errors. Hard 2- and 3-clauses enforce a perfect phylogeny | 5.2 GB | [scSequencing_Mehrabadi.zip](http://www.cs.toronto.edu/maxsat-lib/maxsat-instances/2020/weighted/scSequencing_Mehrabadi.zip) | `mse/` |
| `bio-repair` (MSE 2017) | 30 instances that repair large biological networks so that they agree with experimental data (Gebser et al., KR 2010). They were translated from ASP via pseudo-Boolean constraints, so much of their structure comes from cardinality encodings. The instances of Guerra and Lynce (2012) were not found | 58 MB | [biorepair.zip](http://www.cs.toronto.edu/maxsat-lib/maxsat-instances/downloads/unweighted/biorepair.zip) | `mse/` |
| `haplotyping-pedigrees` | Weighted instances of haplotype inference with pedigree information. The link to the 500 instances of Marques-Silva et al. (2011) is dead, and this family is very likely the same source | 558 MB | [haplotyping-pedigrees_wt.zip](http://www.cs.toronto.edu/maxsat-lib/maxsat-instances/downloads/weighted/haplotyping-pedigrees_wt.zip) | `mse/` |
| `rna-alignment` (MSE 2017), `phylogenetic-trees` (MSE 2020) | RNA alignment with pseudoknots. Maximum compatibility of phylogenetic characters: 90 Horn instances with 6–74 million clauses. Both are far from Max 2-SAT and have low priority | – | MaxSAT Lib, Zenodo (Section 2) | – |

### VLSI design

Via minimization (Barahona et al., 1988) reduces to Max-Cut. We found no public instances.

## 2. Classic benchmarks

| Set | Content | Size | Download | Folder |
|---|---|---|---|---|
| MaxSAT Evaluation collection, version 2026 | All instances of the MaxSAT Evaluations, in normalized WCNF. Each instance is one xz file, and each submission year is one zip (2007: 1 MB; 2019: 11.6 GB; 2020: 18.7 GB; 2026: 18.2 GB). Metadata is in two SQLite databases read with GBD. `meta.db` holds the family, the optimal and best-known costs, and the tracks. `base.db` holds the numbers of soft and hard clauses of each length 1–9, the weights and the degrees. License CC BY 4.0 | 58.9 GB; metadata 52 MB | [Zenodo](https://doi.org/10.5281/zenodo.21283147); [description of the metadata](https://github.com/maxsat-evaluations/data/blob/main/metadata.md) | `mse/` |
| MaxSAT Lib (Toronto) | The evaluation instances sorted by family, one zip per family: `downloads/unweighted/<family>.zip` and `downloads/weighted/<family>_wt.zip`. Newer families are under `<year>/` | per family | [unweighted](https://www.cs.toronto.edu/maxsat-lib/maxsat-instances/master-set/unweighted/), [weighted](https://www.cs.toronto.edu/maxsat-lib/maxsat-instances/master-set/weighted/) | `mse/` |
| Random tracks of the MaxSAT Evaluations 2006–2016 | Random Max-2-SAT and Max-3-SAT. The old site maxsat.udl.cat is down, and its archives are not in the Wayback Machine. Check `meta.db` for these families | – | – | – |
| Borchers and Furman (1999) | Random Max-2-SAT and Max-3-SAT test problems, unweighted and weighted. A common test set for exact Max-SAT algorithms | – | [Wayback copy of satprobs.tar.gz](http://web.archive.org/web/20060919222011/http://infohost.nmt.edu:80/~borchers/satprobs.tar.gz) (the original page is unreachable) | `borchers/` |
| Gset (Helmberg and Rendl, hosted by Y. Ye) | 71 Max-Cut graphs, G1–G81, generated by rudy: random, planar and toroidal, with 800–20,000 nodes. Only best-known cuts are available, and most are not proven optimal | 10.6 MB | [Gset](https://web.stanford.edu/~yyye/yyye/Gset/) | `gset/` |
| Biq Mac, other sets | Max-Cut on random graphs from rudy (60–100 nodes). QUBO instances from Beasley; Glover, Kochenberger and Alidaee; and Billionnet and Elloumi (20–500 variables). Optimal values or bounds are known | 9.6 MB for the whole library | [biqmac_all.tar.gz](https://biqmac.aau.at/library/tar_files/biqmac_all.tar.gz) | `biqmac/` |
| MQLib (Dunning, Gupta, Silberholz, 2018) | 3,296 Max-Cut and QUBO instances from many sources, with instance features, plus implementations of many heuristics. The repository lists the instances in `data/metrics.csv` and fetches them from an S3 bucket with `scripts/downloadGraph.py` (not checked) | – | [MQLib/MQLib](https://github.com/MQLib/MQLib) | `mqlib/` |

## 3. Generated instances

Random families of growing size show how the running time scales with n. The public sets show the behavior on real data.

- **Spin glasses and random graphs:** rudy (Section 1).
- **The classes of the paper:**
  - `make_instance` in `scripts/verify_dense_max2sat_random_models.py` generates the semirandom and biased random models.
  - `random_formula` in `scripts/explore_soft_count.py` generates random signs on G(n, p).
  - `scripts/explore_paley_maxcut.py` builds Max-Cut on Paley graphs.
  - These can be extended to regular expanders and block models.

## 4. Order of downloads

1. Small sets with known optima: Biq Mac (9.6 MB), Gset (10.6 MB), Borchers and Furman, and the MaxSAT Lib family `maxcut` (0.8 MB). Done on 2026-11-03, except Gset: its graphs have 800–20,000 nodes, far beyond exact search, and most of its values are not proven optimal.
2. The MaxSAT metadata (52 MB). From `base.db`, select the instances whose soft clauses have length at most 2 and that have few hard clauses. Then download only those families. The metadata was downloaded on 2026-11-05 to `mse/metadata/` (Zenodo record 21283148, the 2026 version; MD5 checked). The selection is still open; a first sample of families with hard clauses, for C17, is in Section 7 (13 Nov).
3. The application sets, smallest first: `generalized-ising` (5 MB), `bio-repair` (58 MB), `haplotyping-pedigrees` (558 MB), protein design (1.7 GB), single-cell phylogeny (5.2 GB).
4. Generated families, for the scaling experiments.
5. The evaluations' collection for C49's lists (approved on 2026-11-23; `solver/PLAN.md`, C49): the 14 submission-year zips of Zenodo record 21283148 (version 2026) that hold the 591 chosen instances not on disk, 58,888,821,962 bytes (54.8 GiB), to `mse/collection/` by `fetch_collection.sh`, each checked against Zenodo's MD5 sum. Each instance is a normalized WCNF file named by its hash in `meta.db`, `<hash>.wcnf.xz`. The zips stay packed; `python3 -I solver/tools/analysis/c49_lists.py unpack` takes the chosen files out into `mse/collection/files/`.

## 5. What is in place (2026-11-03)

Three scripts rebuild the sets, run in this order:
- `fetch.sh` downloads step 1 into the subfolders, checks the SHA-256 sums and unpacks. The archives hold only regular files with relative paths.
- `prepare.sh` makes the files readable by msolver and generates the random families. It has two fixes:
  - The weighted Borchers files have a `p cnf` header but a weight before each clause, so readers take them for plain CNF. Their copies in `borchers/wcnf/` have the header `p wcnf`.
  - The MaxSAT Lib instances are gzipped; they are unpacked next to the archives.
- `python3 -I manifest.py` writes `sets.csv`: one row per instance, with the set, the path, the format (`maxcut` means `--format=maxcut`), the SHA-256 sum, and the known optimum if there is one. The known optima come from `optima_*.csv`.
- The experiment runner reads `sets.csv` as its file of known optima (`optima = "../data/sets.csv"` in a grid).

The sets, 560 instances:

| Set | Instances | Known optima |
|---|---:|---|
| `biqmac-rudy`: Max-Cut on rudy graphs, 60–100 nodes (`g05`, `pm1s`, `pm1d`, `w`, `pw`) | 130 | all, from `biqmaclib.pdf`, Tables 6–8 |
| `biqmac-ising`: Liers' spin glasses, 1D chains with 100–300 spins, 2D tori with 100–400 spins, 3D tori with 125–343 spins | 48 | all, from Tables 9–10 |
| `borchers-2sat`, `-3sat`, `-w2sat`, `-w3sat`: 50, 100 and 150 variables | 17, 11, 17, 10 | none in the archive |
| `mse-maxcut-bipartite`, `-dimacs`, `-random`, `-spinglass`: MaxSAT Lib family `maxcut` | 100, 62, 40, 25 | none in the archive; the MaxSAT metadata (step 2) has them |
| `gen-gnp-d4`, `-d6`, `-d10`, `-d16`: Max 2-SAT with random signs on G(n, p), n = 160, 130, 85, 60 | 10 each | – |
| `gen-paper-unbiased`, `-biased`, `-random_support`: the paper's models, n = 55, 50, 70 | 10 each | – |
| `gen-maxcut-reg3`, `-reg4`, `-sbm`: Max-Cut with unit weights on random 3- and 4-regular graphs (n = 220, 130) and a two-block model (n = 140, p<sub>in</sub> = 0.05, p<sub>out</sub> = 0.2) | 10 each | – |

The generated families use seeds 1–10. Their sizes were chosen so that the failed-literal baseline (`--ls --ub=failed --value=jw`) needs seconds to tens of seconds per instance; the sparse families have heavy tails, so a few instances take much longer.

`biqmac/ising/ising_all.tar.gz` was downloaded too, but its chains are identical to those in `biqmac/all/mac/ising/`, so the sets do not use it.

msolver confirms the known optima of the 16 Biq Mac instances it solves quickly: the tori `t2g10` and `t3g5` and the graphs `pm1s_80`. The results are in `solver/results/t17_confirm.csv`. The dense Biq Mac graphs, such as `g05_60`, take more than 2 minutes.

## 6. Hard and soft clauses in the MaxSAT collection (2026-11-05)

`python3 -I mse_shares.py` reads the metadata in `mse/metadata/` (step 2 of Section 4). For each instance, `base.db` gives the numbers of hard and soft clauses of each length, and `meta.db` gives the family and the tracks. Since 2017, the evaluations have had unweighted and weighted tracks, without random instances. From 2009 to 2016, they had industrial, crafted and random categories.

| Instances | Count | With hard clauses | Hard clauses among all clauses, median | All soft clauses are units | Variables in no soft clause, median lower bound |
|---|---:|---:|---:|---:|---:|
| Tracks 2017–2026 | 6,005 | 92.8% | 98.0% | 83.2% | 85.0% |
| Tracks 2017–2026, exact or complete | 5,768 | 92.8% | 98.0% | 83.3% | 85.0% |
| 2009–2016, industrial | 2,136 | 94.3% | 98.1% | 87.6% | 91.0% |
| 2009–2016, crafted | 1,993 | 75.2% | 88.1% | 59.2% | – |
| 2009–2016, random | 1,865 | 22.5% | 0.0% | 0.0% | – |
| Whole collection | 50,745 | 91.3% | 94.8% | 71.6% | 54.5% |

- The last column counts only the instances with hard clauses and without soft clauses longer than 9. It is a lower bound: the soft clauses have Σ<sub>k</sub> k·s<sub>k</sub> literal occurrences, where s<sub>k</sub> is the number of soft clauses of length k, so they contain at most that many variables. For crafted and random instances, the median bound is 0, which says nothing.
- The whole collection includes the submitted instances that no track used: only 12,253 of its 50,745 instances are in a track.
- 433 instances of the tracks since 2017 (7%) have no hard clauses. They come from 11 families: max-cut (144), SeanSafarpour (83), ramsey-numbers (39), drmx-cryptogen (37), frb (35), drmx-atmostk (35), set-covering (24), generalized-ising-model (21), circuit-debugging (9), random-maxcut (5) and packup (1).

So a typical instance of the tracks since 2017, and of the industrial category before, consists almost entirely of hard clauses, with soft unit clauses as the objective, and most of its variables occur in no soft clause. For such a variable, C(v) allows the nonpreferred value only where a hard clause forces it (Lemma 2.4′ in `solver/notes/practical_design_notes.md`, Section 1). The 560 instances of Section 5 resemble the 7% without hard clauses. T19 in `solver/PLAN.md` tests whether hard clauses weaken C(v).

## 7. The C17 sample (2026-11-13)

Ticket C17 in `solver/PLAN.md` (every variable gets its constraint, also in hard clauses) needs instances with hard clauses, which the sets of Section 5 lack. Ten small unweighted families of the MaxSAT Lib master set (the version of April 2020) were chosen with the metadata of Section 6, for small instances and different structure. `fetch.sh` downloads them (15.4 MB of zip files) and checks their SHA-256 sums, and `prepare.sh` unpacks the gzipped WCNF next to them. The instances lie under `mse/<family>/maxsat_instances/`.

| Family | Instances | Zip |
|---|---:|---:|
| `maxclique` | 157 | 7.3 MB |
| `maxone` | 140 | 1.2 MB |
| `kbtree` | 54 | 0.28 MB |
| `drmx-cryptogen` | 40 | 2.9 MB |
| `drmx-atmostk` | 36 | 0.20 MB |
| `routing` | 30 | 0.78 MB |
| `frb` | 25 | 1.4 MB |
| `logic-synthesis` | 17 | 0.44 MB |
| `max-realizability` | 7 | 0.38 MB |
| `wqueens` | 7 | 0.05 MB |

## 8. The family ramsey (2026-11-14)

Ticket C18 in `solver/PLAN.md` (the representation of the constraints as clauses) needs instances with counting constraints, and these need soft clauses of two or more literals. In the unweighted MaxSAT Lib master set (the version of April 2020), the metadata of Section 6 shows such soft clauses only in `maxcut` (Section 5), `kbtree` (Section 7) and `ramsey`; the application families checked have unit soft clauses only. `fetch.sh` downloads `ramsey` (0.66 MB, 48 instances, no hard clauses) and checks its SHA-256 sum; the instances lie under `mse/ramsey/maxsat_instances/`.
