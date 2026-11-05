#pragma once

#include <cstdint>

#include "instance.hpp"

namespace accusolver {

struct PreprocessStats {
    std::uint64_t merged = 0;    // identical soft clauses merged
    std::uint64_t resolved = 0;  // applications of the resolution rule below
};

// The paper's Preprocess (Lemmas 2.1 and 2.2), generalized to clauses of any
// length. Identical soft clauses are merged first. Then, while two soft
// clauses (A | b) and (A | -b) exist, with weights w1 and w2 and
// m = min(w1, w2), both lose weight m, the soft clause A gains weight m, and
// the satisfied constant grows by m. If A is empty, it is the empty clause:
// its weight goes into the falsified constant. With A empty this is unit
// clause cancellation (Lemma 2.1), and with |A| = 1 it is Lemma 2.2.
//
// Every complete assignment keeps its score and its cost. The hard clauses
// are copied unchanged. The rule strictly lowers the sum over soft clauses
// of weight times length, so the loop ends. The result does not depend on
// the input clause order.
Instance preprocess(const Instance& instance, PreprocessStats* stats = nullptr);

}  // namespace accusolver
