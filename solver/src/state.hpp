#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "instance.hpp"
#include "literal.hpp"

namespace msolver {

using ClauseId = std::uint32_t;

// The value of a variable or a literal under the current partial assignment.
enum class Value : std::uint8_t { False = 0, True = 1, Unassigned = 2 };

// The search state: a partial assignment on a trail with decision levels and,
// for every clause, the numbers of its true and false literals. From these
// counters it keeps the satisfied, falsified and open soft weight, and the
// number of falsified hard clauses. Assigning or undoing a literal costs
// O(occurrences of its variable).
//
// The state refers to the instance, which must outlive it. Every clause of a
// normalized instance has distinct variables, so assigning a variable changes
// the counters of a clause at most once.
class State {
public:
    explicit State(const Instance& instance);

    const Instance& instance() const { return inst_; }
    std::uint32_t num_vars() const { return inst_.num_vars; }
    std::size_t num_clauses() const { return size_.size(); }

    Value value(Var v) const { return values_[v]; }
    Value lit_value(Lit l) const {
        const Value v = values_[var_of(l)];
        if (v == Value::Unassigned) return v;
        return (v == Value::True) != is_negative(l) ? Value::True : Value::False;
    }

    // The trail lists the true literals in the order they were assigned.
    // Decision level k starts at trail position trail_lim_[k - 1].
    int decision_level() const { return static_cast<int>(trail_lim_.size()); }
    std::span<const Lit> trail() const { return trail_; }
    int level(Var v) const { return level_[v]; }  // only for an assigned variable

    // Opens a new decision level.
    void new_decision_level();
    // Makes the unassigned literal l true at the current decision level.
    void assign(Lit l);
    // Undoes every assignment above the given level, which must be at most
    // the current one, and closes those levels.
    void backtrack(int level);

    std::uint32_t size(ClauseId c) const { return size_[c]; }
    std::uint32_t num_true(ClauseId c) const { return num_true_[c]; }
    std::uint32_t num_false(ClauseId c) const { return num_false_[c]; }
    bool is_satisfied(ClauseId c) const { return num_true_[c] > 0; }
    bool is_falsified(ClauseId c) const { return num_true_[c] == 0 && num_false_[c] == size_[c]; }
    // The clauses that contain the literal l.
    std::span<const ClauseId> occurrences(Lit l) const {
        return {occ_.data() + occ_start_[l], occ_start_[l + 1] - occ_start_[l]};
    }

    // Soft weight of the satisfied clauses, including the satisfied constant.
    Weight satisfied_weight() const { return satisfied_; }
    // Soft weight of the falsified clauses, including the falsified constant.
    Weight falsified_weight() const { return falsified_; }
    // Soft weight of the clauses that are neither satisfied nor falsified.
    Weight open_weight() const { return open_; }
    std::uint32_t num_falsified_hard() const { return num_falsified_hard_; }
    bool hard_violated() const { return inst_.hard_conflict || num_falsified_hard_ > 0; }

    // Recomputes every counter and weight, and checks the trail. For tests
    // and Debug checks: it costs O(size of the instance).
    bool consistent() const;

private:
    void unassign(Lit l);

    const Instance& inst_;
    std::vector<std::uint32_t> size_;
    // The clauses containing literal l are occ_[occ_start_[l] .. occ_start_[l + 1]).
    std::vector<std::uint32_t> occ_start_;
    std::vector<ClauseId> occ_;

    std::vector<Value> values_;
    std::vector<int> level_;
    std::vector<Lit> trail_;
    std::vector<std::uint32_t> trail_lim_;

    std::vector<std::uint32_t> num_true_;
    std::vector<std::uint32_t> num_false_;
    Weight satisfied_ = 0;
    Weight falsified_ = 0;
    Weight open_ = 0;
    std::uint32_t num_falsified_hard_ = 0;
};

}  // namespace msolver
