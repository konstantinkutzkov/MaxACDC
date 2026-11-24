# C51: a faster choice of the counting forms, design (24 November)

The user, 24 Nov: "Yes, let us examine only idea 4. We already have overall good running time, so no need to start nitpicking on every possible opportunity to save a few seconds. But bigger savings like the one you suggest are always worth considering."

## Where the time goes

The stage timings (`notes/results.md`, the section on stage times) put almost all of the encoder's time in the selection on the counting-heavy formulas:
- `circuit-debugging`: 38.4 of 39.8 s, with 264,000 counting constraints (MaxACDC);
- `ramsey-numbers`: all 2.95 s, with 40 constraints (WMaxACDC).

`SeanSafarpour` (23 s, 3.8 million counting constraints, no hard clauses) is very likely the same case. The selection estimates the size of every candidate that passes the gate, and for a counting constraint that means choosing its form.
- MaxACDC: `encChooseForm`, `maxacdc/code/core/AcdcEncode.cc`.
- WMaxACDC: `encPlan`, which caches its result.

The choice is the same in both:
- the totalizer by default;
- the sequential counter when it is strictly smaller (unit weights and b ≥ 1 only);
- the plain family (one clause per minimal set of terms whose weight exceeds the bound) when it has at most 10^6 sets and is no larger than the smaller of the other two.

Computing it takes three sizes:
- **The sequential counter's:** a formula, O(1).
- **The plain family's:** `encPlainCount`.
  - In MaxACDC it is a table of b + 1 counters filled once per term, O(n · b), whatever the size of b.
  - In WMaxACDC it uses the same table when (b + 1) · n ≤ 2 · 10^6, and otherwise enumerates the sets up to 10^6 + 1 of them.
- **The totalizer's:** `encGteNode`, a recursion over a balanced tree of the terms. Each node keeps its output values in a `std::map` and walks every pair (a, c) of its children's values, plus 0, with a map lookup per pair. A node whose children have α and γ values costs (α + 1)(γ + 1) map operations. With unit weights α and γ grow with the number of terms below the node, so the whole tree costs about n²/2 map operations for n terms. WMaxACDC stops the count once clauses plus variables pass 10^6 (`GTE_CAP`), so a wide weighted constraint walks up to a million pairs first.

MaxACDC also chooses the form again, from scratch, when it writes each kept constraint.

From the code the totalizer's count is the likely main cost on `circuit-debugging`: about n²/2 map operations per candidate, against n · b table steps for the plain count, with b small there. On `ramsey-numbers` the plain family's enumeration (large weights, so no table) may count as much. A profile would separate the two; the design below removes the totalizer's cost exactly and the plain family's cost for unit weights.

## The design: the same numbers, computed without walking the pairs

1. **The totalizer's size from the children's sizes.** The map version counts, at a node other than the root, one clause for every pair of child values except (0, 0): exactly (α + 1)(γ + 1) − 1 clauses, a product, without walking the pairs. At the root it counts the pairs whose sum reaches K. With the values in sorted vectors, two pointers count them in α + γ steps.
2. **The new variables of a node** are the distinct sums min(a + c, K), 0 excluded.
   - With unit weights the values below a node are 1, ..., min(leaves, K), so a node adds min(α + γ, K) variables: a formula.
   - With other weights the sums go into a bitset of K + 1 bits, the child values in sorted vectors. On unweighted formulas the weights after the gcd are small multiplicities, and K = b + 1 is small, so this costs (γ + 1) shifts of K/64 words per node instead of (α + 1)(γ + 1) map operations.
   - For a large K (weighted formulas) the sums come from merging sorted vectors. That is still the pairwise walk, but without maps.
3. **WMaxACDC's cap checked per node.** Since a node's clause count is known from its children's sizes before its sums are formed, a node that would pass 10^6 stops the count before any pair is walked. The map version stops exactly when the running total passes the cap, and the total only grows, so stopping at the node gives the same answer (false, or the same counts).
4. **The plain family for unit weights:** every set of b + 1 terms exceeds the bound and no smaller set does. So the count is C(n, b + 1), computed with saturation at 10^6 + 1 in at most b + 1 multiplications, instead of the n · b table. Other weights keep the table, and WMaxACDC keeps its enumeration.

The sequential counter and the decision rule stay as they are, and so does the writer. So every chosen form, every size the budget counts, and every clause written stay the same.

Not proposed: computing the totalizer's size only when it can change the choice (for example not at all when the plain family already wins). That needs care with ties, and after steps 1 to 4 it would save little.

## Checks

1. **Exactness:** in the debug builds both the old and the new counts run for every constraint, and an assertion requires the same plain count, clauses, variables and cap answer. The gate's fuzzers and encoder tests pass thousands of constraints through it. The release builds use only the new counts.
2. **The same encodings** on a sample of counting-heavy files, as the chain check did: one small file each of `circuit-debugging`, `SeanSafarpour` and `ramsey-numbers`, plus two other families with counting constraints. The dumps before and after must be identical.
3. **The time:** the stage timings again on `circuit-debugging` and `ramsey-numbers`, about one minute.

Expected effect, from the counts above and not yet measured: the selection on `circuit-debugging` from 38 s to about a second, and `SeanSafarpour` likewise. On `ramsey-numbers` the effect is uncertain if its plain family's enumeration dominates, since step 4 covers unit weights only.

## Done (24 November)

The user: "Yes, implement it". Steps 1 to 4 are in both solvers.
- **Checks:** the gate passed with 0 failures; the debug builds compared every constraint's counts with the old ones, and the comparison never failed. The encodings are the same on seven counting-heavy files.
- **Time:** the selection on `circuit-debugging` fell from 38.4 s to 0.8 s (encoder from 39.8 s to 2.2 s), and on `ramsey-numbers` from 2.95 s to 0.07 s. Details in `notes/results.md`.
