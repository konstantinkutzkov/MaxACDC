# C41: weight classes for wide weighted constraints (a design option, 21 November)

## The question

The user, 21 Nov: "Can we obtain from a weighted constraint a set of unweighted constraints (it will be again some greedy selection for the most likely outcomes)? Then convert those to clauses using the encoding that we already have?" Then: "Yes, write it up and measure it on the chains."

## Why it comes up

A counting constraint reads: G, or the true terms weigh at most B. G is the preferred literal ℓ and the escapes; each term is one literal, and its weight is the total weight of the soft clauses that give it.

- **The plain form** writes one hard clause per minimal violating set, a smallest set of terms whose weights exceed B: "G, or not all of these terms". Without helper variables no smaller encoding exists, since every minimal set is a prime implicate of a monotone condition and so must appear word for word. The minimal sets form an antichain, so d terms have at most C(d, ⌊d/2⌋) of them. Equal weights reach that bound; skewed weights give fewer.
- **Unweighted, a wide constraint does not need the plain form.** With equal weights the bound b is below the number of terms, and a counter (Sinz's sequential counter, the generalized totalizer) counts the true terms up to b in about d × b clauses. MaxACDC writes whichever form is smaller.
- **With large distinct weights the counters stop being small.** The sequential counter needs equal weights. The totalizer keeps one helper variable per distinct partial sum up to B + 1; random weights make almost every sum distinct, and B runs to millions.
- **So wide weighted constraints are cut.** WMaxACDC and `tools/acdcw.py` keep the 12 heaviest terms with the same bound, which is weaker and still exact (`notes/c07_design.md`, sections 3 and 5). The 12 is a choice, made for C07's first route, which wrote the plain form only: it caps a constraint at 924 clauses. On the chains, the 12 heaviest terms carry a median 97 to 99% of a variable's weight.

## The idea: cardinality constraints that the weighted one implies

For any set T of terms, let k be the largest number of T's lightest terms whose weights fit within B. Then "G, or at most k of T" follows from the weighted constraint: any k + 1 terms of T weigh at least as much as the k + 1 lightest, which exceed B. Since it follows, adding it keeps the optimum, as any weakening of our constraints does.

- In integer programming these are the cover inequalities of a knapsack constraint. Our plain clauses are the special case where T is a minimal cover and k = |T| − 1.
- One cardinality constraint stands for all C(|T|, k + 1) plain clauses of T's (k + 1)-subsets, in a counter of about |T| × k clauses. That is where counting beats the plain form.

## The class encoding

Three parameters: h, r and f.
- The h heaviest terms stay exact, each a class of its own.
- The other terms of weight at least f × B go into classes of ratio r below the heaviest of them: class k holds the weights in (w_top / r^(k+1), w_top / r^k]. Each term is rounded down to the lightest weight in its class.
- Lighter terms are dropped.

Each class of two or more terms gets a unary counter, "at least j terms of the class are true", up to the largest count any clause needs. One clause is written per minimal combination of counts whose rounded weight exceeds B: "G, or class 1 below j₁, or class 2 below j₂, …".

- **Exact:** rounding down and dropping only weaken the constraint, and the clauses forbid exactly the assignments whose rounded weight exceeds B.
- **Special cases:** h = 12 with every lighter term dropped is today's cut; every term exact is the full plain form; one class for everything is a single cardinality constraint.
- **Strength:** inside a class every term counts as the class's lightest. Finer classes and more exact terms keep more strength, at more size.

## Measured on the 30 chains

`tools/analysis/c41_classes.py`, no solver runs, rows in `results/c41_classes.csv`; the results are in `notes/results.md`, "C41: weight classes on the Ising chains". In short:
- **Rounding the heavy terms loses too much.** With no exact term, the classes catch 81 to 83% of the violations that the weighted constraint forbids; today's cut catches 97 to 99%.
- **Counting the tail beyond 12 exact terms is exact and stronger than the cut, but not cheaper than widening the cut.** At about the same size, the plain form over the 16 heaviest terms is as strong as, or stronger than, the 12 exact terms plus a counted tail with a budget of 1,000 clauses per constraint. Only at much larger sizes does the counted tail pay: with a budget of 10,000 it matches the plain form over 20 terms with 57% of its clauses on the chains of power 2.5.
- **Why:** the tail is a long run of small weights spread over a factor of a thousand, not a few groups of equal weights. Rounding within classes loses much of it, and the combinations of counts multiply.

So on the chains the cheapest gain in strength is a wider cut. The class encoding should pay where a tail has few distinct weights, as in weighted families whose weights come in a handful of levels; a class of equal weights loses nothing to rounding.

## Options, each on the user's go

1. **Measure whether more strength helps the search.** A 5-minute screen of the 30 chains with the cut at 12 and at 16 terms (`-acdc-max-terms=16`, already a switch). The catch rate is a static measure; the clauses also cost propagation time.
2. **The class encoding as a form of WMaxACDC**, behind a switch, with a budget per constraint, for weighted families with few weight levels. Its counters exist already (Sinz's sequential counter in `core/AcdcEncode.cc`); the new parts are the classes and the clauses over counts.
3. **Find the families where it pays:** count the distinct weights per constraint in the weighted families on disk, or downloadable.
