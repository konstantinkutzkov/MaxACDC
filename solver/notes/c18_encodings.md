# C18, step 1: CNF encodings of the counting constraints (14 November)

A literature survey (publishers' pages, arXiv, authors' pages) of the encodings of cardinality and pseudo-Boolean constraints into CNF, read for our constraint: if ℓ_v is false and no escape holds, at most b_v of the terms T_v are true. Terms can carry small integer weights (merged equal terms); there is one constraint per variable, over overlapping neighbourhoods. Below, n = |T| and k = b. "GAC" means that unit propagation derives every literal the constraint implies. Points marked "(derived)" are our own reasoning, not taken from a paper.

## What it means for us

1. **The condition and the escapes cost one clause.** Build the counter over T_v without the condition and add the single clause (ℓ_v ∨ escapes ∨ ¬o_{b+1}); GAC is kept (derived from Boudane, Jabbour, Raddaoui and Sais, LPAR 2018, Prop. 1: the standard GAC encodings are Horn, so guarding only their negative clauses keeps GAC). Guarding every clause of an encoding loses GAC; they show it for the sequential counter. For the sequential counter, guard its n overflow clauses, or widen its register by one and guard one output. In constraint programming this is half reification (Feydy, Somogyi and Stuckey, CP 2011).
2. **Merged terms enter as weighted leaves, not as repeated inputs.** Duplicated inputs break GAC (Eén and Sörensson 2006: "arc-consistency is broken by the duplication of inputs"). GAC encodings with weights: the generalized totalizer and its reduced form, the weighted sequential counter, BDDs. With small weights and b ≤ Σw/2 they stay of order n·b.
3. **For "at most", the upward half of a counter is enough** (inputs true ⇒ counter outputs true). The other half is needed only for "at least", "exactly" or full reification.
4. **Sizes at our ranges (derived).** n = 10, k = 2: the plain family has 120 clauses; the sequential counter has 43 clauses and 18 auxiliary variables. n = 100, k = 50: the plain family has about 10^29 clauses; the sequential counter has 9,949 clauses and 4,950 auxiliary variables. For small constraints the plain family is competitive, which supports a choice per constraint.
5. **No theory says how much propagation is worth.** Weaker, smaller encodings win on some benchmark sets (Bofill et al., AIJ 2022), and the order of the literals inside an encoding can matter more than the encoding itself (Reeves, Filipe, Hsu, Martins and Heule, AAAI 2025). Known tools for the trade-off:
   - a choice of encoding per constraint (MiniSat+, PBLib) or per sub-network (Abío, Nieuwenhuis, Oliveras and Rodríguez-Carbonell, CP 2013, GAC kept);
   - "encode or propagate" (Abío, Nieuwenhuis, Oliveras, Rodríguez-Carbonell and Stuckey, CP 2013): start with a propagator and write a constraint's encoding once its explanations become many or repetitive. This is our check plus kept explanations (C15) in a known, studied form. Their Lemma 1: a propagator without auxiliary variables can need exponentially many explanations, so the extreme without auxiliary variables fails on proof size, not only on propagation.
6. **Two gaps that look open, so possible contributions.**
   - Sharing counters across overlapping neighbourhoods is barely studied: structural hashing of circuits, reuse of totalizer subtrees keyed by their leaf sets; Abío et al. (CP 2013) name it as future work.
   - No CNF encoding of one-flip dominance constraints of counting form for exact SAT or MaxSAT was found.
7. **Closest structural analogues**, each encoded separately: per-vertex conditional cardinality constraints over neighbourhoods in the MaxSAT encodings of maximum clique (Ignatiev, Morgado and Marques-Silva, IJCAI 2017) and of k-plexes (Jabbour et al., AAMAS 2022, with Boudane's encodings).

## The encodings

| Encoding | Key paper | Auxiliary variables | Clauses | Unit propagation | Weights |
|---|---|---|---|---|---|
| Plain family | folklore | 0 | C(n, k+1) | GAC | one clause per minimal violating set |
| Sequential counter | Sinz, CP 2005 | k(n−1) | 2nk + n − 3k − 1 | GAC | weighted version GAC (Hölldobler, Manthey and Steinke, KI 2012) |
| Totalizer | Bailleux and Boufkhad, CP 2003 | O(n log n); O(n log k) with outputs cut at k+1 | O(n²); O(nk) cut | GAC | via the generalized totalizer |
| Sorting networks | Eén and Sörensson, JSAT 2006 | O(n log² n) | O(n log² n) | GAC for cardinality | not GAC (duplicated inputs) |
| Cardinality networks | Asín, Nieuwenhuis, Oliveras and Rodríguez-Carbonell, SAT 2009, Constraints 2011 | O(n log² k) | O(n log² k) | GAC | as sorting networks |
| BDD | Eén and Sörensson 2006; Abío et al., JAIR 2012 | one per node, at most n(k+1) nodes | 2 per node | GAC | native |
| Generalized totalizer | Joshi, Martins and Manquinho, CP 2015 | per node, the distinct subset sums up to k+1 | as the totalizer for equal weights | GAC | native |
| Adders | Warners 1998; Eén and Sörensson 2006 | O(n) | O(n) | not GAC | native |

Others: the polynomial watchdogs (Bailleux, Boufkhad and Roussel, SAT 2009; the global one only detects violations, the local one is GAC at about n times the size) and binary merge (GAC); the modulo totalizer (Ogawa et al., ICTAI 2013; smaller than the totalizer, propagation not established); the commander and k-product encodings (GAC; the k-product is the smallest known GAC encoding for small constant k). Incremental use: the totalizer in MaxSAT solvers (Martins, Joshi, Manquinho and Lynce, CP 2014).

## Size against propagation

- A polynomial GAC decomposition exists if and only if the propagator has polynomial monotone circuits (Bessiere, Katsirelos, Narodytska and Walsh, IJCAI 2009). Threshold functions have them, so the question is the constants.
- Lower bounds. At-most-one: GAC encodings need at least 2n + √n − O(1) clauses (Kučera, Savický and Vorel, TCS 2019); without any propagation assumption at least 2n + √(n+1) − 2, and at-most-k at least 2(n−k) + Ω(√(n−k)) (Krapivin, Przybocki and Subercaseaux, arXiv 2026). With n^α auxiliary variables, majority needs about 2^(n^(1−α)) clauses, while every symmetric function has an encoding with at most 18n clauses (Emdin, Kulikov, Mihajlin and Slezkin, Theory of Computing Systems 2024): the trade-off between auxiliary variables and clauses behind our two extremes. No nontrivial lower bound was found for GAC encodings of at-most-k with k ≥ 2.
- Weaker and smaller sometimes wins (Bofill et al. 2022; the grid compression of Krapivin et al. 2026, not GAC, was competitive in their preliminary tests). Eén and Sörensson add clauses to make their BDD encoding GAC: "small does not necessarily mean good".
- Comparisons. Joshi et al. (2015), instances solved: generalized totalizer 323, BDD 319, binary merge 242, watchdog 212, adder 172, weighted sequential counter 165, sorter 146. Frisch and Giannaros (ModRef 2010): the sequential counter was fastest for k ≥ 2. Bofill et al. (2022): no single best encoding.

## Sharing across constraints

- Structural hashing merges identical sub-circuits of different constraints (Eén and Sörensson 2006); one BDD can serve many constraints, given a global variable order (Abío et al. 2012, not done there); totalizer subtrees are reused across formulas through a hash map keyed by the leaf set (Bofill et al. 2022, §9.2).
- Sharing must be built while encoding: neither subexpression elimination nor equivalent-literal substitution finds it afterwards (Bofill et al. 2022).
- Overlapping windows of SEQUENCE constraints share partial sums (Brand, Narodytska, Quimper, Stuckey and Walsh, CP 2007).
- The order of the literals decides which subtrees two overlapping constraints can share (derived).

## Dominance of counting form in CNF

- Degree-based symmetry breaking for graph search, compiled to CNF (Codish, Gange, Itzhakov and Stuckey, CP 2016).
- CPR clauses in MaxSAT (Ihalainen, Berg and Järvisalo, IJCAR 2022; see C17) and PR clauses learned during the search (satisfaction-driven clause learning; Heule, Kiesl, Seidl and Biere, HVC 2017).
- Not found: a CNF encoding of one-flip dominance constraints of counting form for exact SAT or MaxSAT.

## References

In the paper's master bib since 14 Nov: `sinz2005towards`, `bailleux2003efficient`, `ihalainen2022clause`, `een2006translating`, `asin2011cardinality`, `abio2012new`, `abio2013parametric`, `abio2013encode`, `bailleux2009new`, `joshi2015generalized`, `bofill2022sat`, `boudane2018efficient`, `kucera2019lower`, `krapivin2026near`, `bessiere2009circuit`, `martins2014incremental`, `codish2016breaking`.

Not added yet (a field not verified): Emdin et al., Theory of Computing Systems 68(5):1291–1311, 2024, doi 10.1007/s00224-024-10168-w; Reeves et al., AAAI 2025; Jabbour et al., AAMAS 2022; Ignatiev et al., IJCAI 2017, doi 10.24963/ijcai.2017/91; Feydy et al., CP 2011; Abío and Stuckey, CP 2012; Heule et al., HVC 2017; Ogawa et al., ICTAI 2013; Frisch and Giannaros, ModRef 2010; Hölldobler et al., KI 2012; Brand et al., CP 2007.
