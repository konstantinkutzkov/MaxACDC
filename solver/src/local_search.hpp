#pragma once

#include <cstdint>
#include <vector>

#include "instance.hpp"

namespace accusolver {

// One-flip hill climbing on complete assignments. It compares assignments
// lexicographically: first by the number of satisfied hard clauses, then by
// the satisfied soft weight. So every assignment that satisfies all hard
// clauses beats every one that does not, and no weight can overflow.
//
// For every variable it keeps the gain of flipping it, as a pair (hard, soft),
// updated incrementally. Each clause keeps the number of its true literals
// and the sum of their variable indices, which is the index of the only true
// literal's variable when there is one.
class OneFlip {
public:
    struct Gain {
        std::int64_t hard = 0;
        Weight soft = 0;
        bool positive() const { return hard > 0 || (hard == 0 && soft > 0); }
        bool operator>(const Gain& o) const { return hard != o.hard ? hard > o.hard : soft > o.soft; }
        bool operator==(const Gain& o) const = default;
    };

    explicit OneFlip(const Instance& instance);

    // Starts from the given complete assignment.
    void reset(const Assignment& assignment);
    void flip(Var v);
    // Flips the variable with the largest positive gain (ties: the smallest
    // index) until no flip improves, or until max_flips flips. Returns the
    // number of flips.
    std::uint64_t climb(std::uint64_t max_flips);

    const Assignment& assignment() const { return values_; }
    Gain gain(Var v) const { return gain_[v]; }
    // Recomputes the clause counters, the gains and the set of improving
    // variables, and compares. For tests.
    bool consistent() const;

private:
    struct Occurrence {
        std::uint32_t clause;
        Lit lit;
    };

    bool lit_true(Lit l) const { return (values_[var_of(l)] != 0) != is_negative(l); }
    void add_gain(Var v, std::int64_t hard, Weight soft);

    const Instance& inst_;
    // The occurrences of variable v are occ_[occ_start_[v] .. occ_start_[v + 1]).
    std::vector<std::uint32_t> occ_start_;
    std::vector<Occurrence> occ_;
    Assignment values_;
    std::vector<std::uint32_t> num_true_;
    std::vector<std::uint64_t> true_sum_;
    std::vector<Gain> gain_;
    // The variables with a positive gain, and each one's position in it.
    std::vector<Var> improving_;
    std::vector<std::int64_t> improving_pos_;
};

struct LocalSearchResult {
    bool found = false;  // whether some local optimum satisfies all hard clauses
    Assignment assignment;
    Weight score = 0;
    std::uint64_t flips = 0;
};

// Runs climb() from `restarts` random assignments, drawn from a fixed-seed
// std::mt19937_64, and returns the best local optimum that satisfies all
// hard clauses.
LocalSearchResult local_search(const Instance& instance, int restarts, std::uint64_t seed);

}  // namespace accusolver
