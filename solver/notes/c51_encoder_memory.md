# C51: what the encoder holds in memory, from the code (24 November)

The user, 24 Nov: "Let us first analyze how the encoder is working before running it again. The code itself should reveal what kind of combinations are generated and stored in memory, and if there isn't an approach that does not need them all at once."

The file: the 217 MiB `exploit-synthesis` instance (hash `5519da`): 2.9 million variables, 10.1 million hard clauses, 1,024 soft clauses. Almost all hard clauses are short, but 1,025 have between 1,000 and 1,601 literals. Measured (`notes/results.md`, the memory section): MaxCDCL peaks at 2.75 GB. MaxACDC holds 2.4 GB when the encoder starts and 9.4 GB at its peak, and 4.6 GB when it ends. Inside the encoder the memory rises in two steps: +1.3 GB in its first second, then +5.5 GB between 35 and 45 s (wall clock), and it falls again before the end at 52 s. The encoder writes 11,649 constraints, as 2.3 million clauses with 4.6 million literals.

Code: `maxacdc/code/core/AcdcEncode.cc` (MaxACDC; WMaxACDC has the same structure).

## What the encoder builds, step by step

| step | what it holds | size on this file (estimate) |
|---|---|---|
| copies, each round (`encInit`) | `H`: every hard clause under the level-0 assignment, one `std::vector<Lit>` each (24-byte header plus its own heap block); `S` likewise for the soft clauses; `hocc`/`socc`: for each literal, the list of clauses holding it (one vector per literal); `d1`, `d2` | `H` 0.4 to 0.5 GB (10.1 million vectors); `hocc` 0.3 to 0.4 GB (5.8 million vectors, 31 million entries, plus growth slack) |
| candidates, each round (pass 1) | an `EncItem` with a full `EncC` for every free variable, twice with `-acdc-nonstrict` (strict and non-strict); each `EncC` copies its escapes, `c.esc = hocc[~pref]` | about 3.1 million items of about 200 bytes (0.6 GB) plus the escape copies (0.1 to 0.2 GB) |
| tests (pass 2) | `binRes` per literal, the lists of tests, a permutation per phase, the records | under 0.1 GB |
| finishing (pass 3) | the surviving constraints are moved into `cs` (324,000 here) while the items stay until the round ends | small after the move |
| selection (`encSelect`) | an estimate, a key and a flag per candidate; the kept ones moved | under 0.1 GB |
| escape writer (`encWriteEscapes`) | for each hard clause of 3 or more literals that is an escape of a kept constraint: one auxiliary variable per escape (pairs), or prefix and suffix chains along the whole clause plus one variable per escape (chains), whichever its cost formula finds smaller; the clauses go into a buffer (`encBufLits`, `encBufBeg`, `encBufLen`, `encBufDead`) | 2.25 million auxiliary variables (`esc_aux`), almost all in the chains of 907 long clauses; about 4.5 million chain clauses |
| inlining (`encInline`) | MaxCDCL's elimination by resolution applied to the auxiliary variables in the buffer: occurrence lists for every auxiliary literal; each eliminated variable's clauses are marked dead and its resolvents appended to the buffer | see below: about 120 million intermediate clauses |
| flush (`encFlush`) | the live clauses go to the solver; the buffer is freed | 2.3 million clauses, 23,089 auxiliary variables kept |
| left after the encoder | `encEscLit`: one (mostly empty) vector per hard clause, assigned before the escape writer and never freed | 10.1 million × 24 bytes = 0.24 GB, kept through the whole search |

## Where the 5.5 GB come from: chains inlined one link at a time

An escape of a constraint through a long hard clause h = (h_0, ..., h_{m-1}) says "every literal of h but -pref is false". With several escapes through the same clause (positions p_1 < ... < p_P), the writer builds a prefix chain Pre[1], ..., Pre[hi-1] (Pre[j]: some of h_0..h_j is true) and a suffix chain from the other end, with two clauses per link, and one variable u_k per escape with the clauses (-u_k, -Pre[p_k - 1]) and (-u_k, -Suf[p_k + 1]).

The inliner then takes the chain variables in the order made. Within a stretch of the chain between two escape positions, each Pre[j] has one negative occurrence (the link to Pre[j+1]) and all the clauses (-h_i, Pre[j]) gathered so far as positive occurrences. Its elimination kills those j' + 2 clauses and appends j' + 1 resolvents (-h_i, Pre[j+1]), where j' counts the positions since the stretch began. MaxCDCL's round-1 rule allows it: the resolvents have no more literals than the clauses they replace. So a stretch of L links appends about L²/2 clauses, each killed again by the next step. The killed clauses stay in the buffer until `encFlush`. At an escape position Pre has two negative occurrences, its elimination would add literals, and it stays.

On this file: `encSelect` estimates each long escape at the clause's length, and the budget used is 15.5 million, so about 12,000 escapes go through long clauses, about 13 per chain clause. With m ≈ 1,300 and 13 escape positions, the stretches are about 100 links long, so each direction appends at least m²/(2P) ≈ 65,000 intermediate clauses per clause. Unequal stretches give more. Over 907 clauses and two directions that is at least 120 million clauses. In the buffer each costs 8 + 4 + 1 bytes of bookkeeping, 8 bytes of literals and a 4-byte occurrence entry, about 25 bytes: 3 GB. The vectors grow by doubling, so a reallocation briefly holds the old and the new copy. That gives the 5.5 GB rise and the steps seen between 35 and 45 s. The quadratic work also takes about 10 s of the encoder's 25 s on this file.

What survives the inlining is small: in each stretch the clauses (-h_i, Pre[e]) for the next escape position e, the links between kept positions and the escape clauses, about 2m clauses per long clause. Over 907 clauses that is about 2.36 million clauses, which matches the 2.3 million written, and about 3P kept variables per clause, which matches the 23,089 kept.

## Approaches that do not need it all at once

1. **Write the inlined form of the chains directly.** Create chain variables only at the escape positions. Connect each literal of a stretch to the next kept position, (-h_i, Pre_k), link the kept positions, and add the escape clauses. That is about 2m + 4P clauses and 3P variables per long clause, written once, with no intermediate clauses and no quadratic work. It is the form the inliner reaches today, so the encoding stays the same up to the numbering of the auxiliary variables (to be checked on dumped encodings). Effect here: the 5.5 GB rise and about 10 s go. The cost formula that chooses pairs or chains changes with it (chains cost about 2m + 4P instead of 3(pre + suf) + ...).
2. **Free what is left behind.** Give `encEscLit` an entry only for the clauses with escapes, and free it after the clauses are written: 0.24 GB here, through the whole search today.
3. **Smaller copies and candidates (the first 1.3 GB).**
   - Hold `H` and `hocc` as flat arrays: one array of literals with offsets, one array of clause indices with offsets per literal. That saves the per-vector headers and heap blocks, about 0.5 GB here.
   - Let a candidate refer to its escapes in `hocc` instead of copying them, marking the removed escapes only where tests remove some.
   - Keep a compact record per candidate (variable, preferred literal, bound, delay, estimate) for the gate and the budget. Build the full constraint only for the ones kept: 11,649 of about 3.1 million candidates here.
4. Not needed for this file: compacting the buffer during the inlining (dropping dead clauses) would also bound the memory, but keeps the quadratic work. Approach 1 removes both.

## Not the cause

The clauses written (2.3 million, a few hundred MB in MaxCDCL), the escape tests, the records (none on this file) and the selection.

## Done (24 November): approaches 1 and 2

The user: "Yes please". Both solvers now write the chains in their inlined form and keep `encEscLit` only for the clauses with escapes, freeing it after writing.
- **Checks:** the same encodings on one file per chain family (35 files); the gate passed with 0 failures.
- **On this file** the peak is 3.9 GB (9.4 before; MaxCDCL 2.75), the encoder takes 9.6 s (28.5 before), and the search holds 3.4 to 3.9 GB (5.1 to 6.7 before; MaxCDCL 2.0 to 2.3). Details in `notes/results.md`.
- **Left:**
  - the first step, 1.3 GB for the copies and the candidates (approach 3);
  - about 0.9 GB of live heap after the encoder that the clauses written do not explain.
