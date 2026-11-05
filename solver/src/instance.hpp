#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "literal.hpp"

namespace accusolver {

// Clause weights and sums of weights. The reader rejects instances whose
// total soft weight does not fit.
using Weight = std::int64_t;

// assignment[v] is 1 if variable v is true and 0 if it is false.
using Assignment = std::vector<std::uint8_t>;

// A weighted partial Max-SAT instance. Every stored clause is normalized: it
// is not empty, it is not a tautology, and it has no repeated literal.
struct Instance {
    std::uint32_t num_vars = 0;

    // Clause i has the literals lits[start[i]] .. lits[start[i + 1] - 1],
    // sorted. weight[i] is its soft weight, 0 for a hard clause.
    std::vector<Lit> lits;
    std::vector<std::uint32_t> start{0};
    std::vector<Weight> weight;
    std::vector<std::uint8_t> hard;

    // Soft weight that every assignment satisfies (soft tautologies) or
    // falsifies (empty soft clauses).
    Weight satisfied_constant = 0;
    Weight falsified_constant = 0;

    // Set by an empty hard clause: no assignment satisfies the hard clauses.
    bool hard_conflict = false;

    // For Max-Cut input, the cut value of an assignment is its score minus
    // cut_offset.
    bool from_maxcut = false;
    Weight cut_offset = 0;

    std::size_t num_clauses() const { return weight.size(); }
    std::span<const Lit> clause(std::size_t i) const {
        return {lits.data() + start[i], start[i + 1] - start[i]};
    }
    std::size_t num_hard() const;

    // The weight of all soft clauses, including both constants. For every
    // assignment, score + cost equals this weight.
    Weight total_soft_weight() const;

    // Normalizes a clause and stores it. Sorts and deduplicates clause_lits in
    // place. A soft tautology or an empty soft clause goes into a constant, a
    // hard tautology is dropped, an empty hard clause sets hard_conflict, and
    // a soft clause of weight 0 is dropped.
    void add_clause(std::vector<Lit>& clause_lits, Weight w, bool is_hard);
};

struct Evaluation {
    bool hard_satisfied = true;
    Weight score = 0;  // satisfied soft weight, the quantity we maximize
    Weight cost = 0;   // falsified soft weight, as in the MaxSAT Evaluation
};

// Evaluates an assignment with at least num_vars entries.
Evaluation evaluate(const Instance& instance, const Assignment& assignment);

}  // namespace accusolver
