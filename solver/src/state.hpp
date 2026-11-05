#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "instance.hpp"
#include "literal.hpp"

namespace accusolver {

using ClauseId = std::uint32_t;
using ConstraintId = std::uint32_t;

// The value of a variable or a literal under the current partial assignment.
enum class Value : std::uint8_t { False = 0, True = 1, Unassigned = 2 };

// A term of a pruning constraint (T11). It is read off the counters of one
// clause:
//  - Falsified: true when the clause is falsified, false when it is
//    satisfied. For a clause (v | D) on the branch v = 0 this is [D false].
//  - TwoTrue: true when at least two literals of the clause are true, false
//    when exactly one is true and all others are false. For a clause
//    (-v | E) on the branch v = 0 this is [E true].
// A term changes between true and false only through open, one literal at a
// time.
enum class TermKind : std::uint8_t { Falsified, TwoTrue };

struct Term {
    ClauseId clause;
    TermKind kind;
    Weight weight;  // positive
    // The literal that the term equals as long as the constraint exists, or
    // kNoLit. The sum check cancels such terms against their negations.
    Lit lit = kNoLit;
};

// The search state: a partial assignment on a trail with decision levels and,
// for every clause, the numbers of its true and false literals. From these
// counters it keeps the satisfied, falsified and open soft weight, and the
// number of falsified hard clauses. Assigning or undoing a literal costs
// O(occurrences of its variable).
//
// The state also holds the pruning constraints sum of weight * term <= rhs.
// Each keeps its slack, the current right-hand side (rhs minus the weight of
// its true terms), and the weight of its open terms. The constraints live on
// a stack: each belongs to the decision level at which it was added, and
// backtracking below that level removes it. Each clause heads a list of the
// terms it feeds, so the counter updates run inside the clause loops of
// assign and undo, in O(1) per term.
//
// On request, the state also keeps the running sum check of the constraints
// (T14, see enable_sum_check) and finds the literals they imply (T13, see
// enable_propagation).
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

    // A soft clause is a unit on literal l if it is open and l is its only
    // unassigned literal. unit_weight(l) is the weight of those clauses.
    // Every unassigned variable y loses at least min(unit_weight(y),
    // unit_weight(-y)) below the current node (unit clause cancellation,
    // Lemma 2.1), and cancelled_weight() is the sum of these minima.
    Weight unit_weight(Lit l) const { return unit_weight_[l]; }
    Weight cancelled_weight() const { return cancelled_; }
    // The unassigned literal of a clause that has exactly one.
    Lit open_literal(ClauseId c) const { return static_cast<Lit>(open_sum_[c]); }
    // For a clause with exactly two unassigned literals, l and another: the other.
    Lit other_open_literal(ClauseId c, Lit l) const { return static_cast<Lit>(open_sum_[c] - l); }
    std::uint32_t num_open(ClauseId c) const { return size_[c] - num_true_[c] - num_false_[c]; }

    // Adds the constraint sum of weight * term <= rhs at the current decision
    // level, and returns its index on the stack.
    ConstraintId add_constraint(Weight rhs, std::span<const Term> terms);
    std::size_t num_constraints() const { return constraints_.size(); }
    // The current right-hand side: rhs minus the weight of the true terms.
    Weight slack(ConstraintId k) const { return constraints_[k].slack; }
    // The weight of the terms that are neither true nor false.
    Weight open_term_weight(ConstraintId k) const { return constraints_[k].open; }
    // The number of constraints with a negative slack.
    std::uint32_t num_violated() const { return num_violated_; }

    // The running sum check (T14). A sum of constraints is a constraint that
    // every completion must satisfy too. The check sums the constraints whose
    // slack is below their open weight; the others can never be violated,
    // and adding them could only weaken the sum. S is the total slack of the
    // summed constraints, and c(x) the weight of their open terms that equal
    // the literal x (Term::lit). Since x + -x = 1, these terms weigh at least
    // P = sum over the variables y of min(c(y), c(-y)) in every completion,
    // so S < P means that no completion satisfies all constraints. S and P
    // change in O(1) per term event; a constraint that enters or leaves the
    // sum costs O(its terms). Call enable_sum_check before adding constraints.
    void enable_sum_check();
    Weight sum_slack() const { return sum_slack_; }
    Weight sum_cancelled() const { return sum_cancelled_; }
    bool sum_violated() const { return sum_slack_ < sum_cancelled_; }

    // Constraint propagation (T13). Setting an unassigned literal x true makes
    // some open terms true at once: the TwoTrue terms whose clause has one
    // true literal and contains x, and the Falsified terms whose clause has -x
    // as its only unassigned literal. If their weight exceeds the slack, x
    // must be false. The state queues a constraint when this may have become
    // possible: when its slack falls, or when a Falsified term's clause gets
    // down to one unassigned literal. It does so only while the slack is
    // below the most weight that one literal can make true in the constraint,
    // fixed when the constraint is added, and below its open weight; a
    // constraint whose slack covers its open weight is never queued again on
    // that path. Backtracking empties the queue. Call enable_propagation
    // before adding constraints.
    void enable_propagation();
    // Scans the queued constraints, appends -x to `implied` for every x found
    // as above, and empties the queue. A violated constraint is not scanned.
    void implied_literals(std::vector<Lit>& implied);

    // Recomputes every counter, weight and constraint, and checks the trail.
    // For tests and Debug checks: it costs O(size of the instance).
    bool consistent() const;

private:
    void unassign(Lit l);

    enum class TermState : std::uint8_t { Open, True, False };
    static TermState term_state(TermKind kind, std::uint32_t num_true, std::uint32_t num_false,
                                std::uint32_t size) {
        if (kind == TermKind::Falsified) {
            if (num_true > 0) return TermState::False;
            return num_false == size ? TermState::True : TermState::Open;
        }
        if (num_true >= 2) return TermState::True;
        return num_true == 1 && num_false + 1 == size ? TermState::False : TermState::Open;
    }
    // Updates the constraints fed by clause c after its counters changed from
    // (num_true, num_false) = (true_before, false_before).
    void update_terms(ClauseId c, std::uint32_t true_before, std::uint32_t false_before);
    void remove_last_constraint();
    // Adds constraint k to the running sum, with its current slack and open
    // literal terms, or removes it with what it contributes.
    void sum_constraint(ConstraintId k, bool add);
    void add_term_weight(Lit l, Weight delta);
    // Queues constraint k for propagation if it may imply a literal.
    void enqueue(ConstraintId k);
    // Adds weight w to the trigger weight of literal x, in the scratch arrays.
    void add_trigger(Lit x, Weight w) {
        if (trigger_weight_[x] == 0) triggers_.push_back(x);
        trigger_weight_[x] += w;
    }

    // A term of a constraint, in the list of the terms of its clause.
    struct Feed {
        ClauseId clause;
        ConstraintId constraint;
        Weight weight;
        TermKind kind;
        std::uint32_t next;  // the clause's previous feed, or kNoFeed
        Lit lit;             // as in Term
        // Whether c(lit) counts the term. One event can change several terms
        // of a constraint on the same clause, so this is kept per term.
        bool in_sum;
    };
    struct Constraint {
        Weight rhs;
        Weight slack;
        Weight open;
        std::uint32_t first_feed;  // its feeds are feeds_[first_feed ..] up to the next constraint's
        int level;
        Weight max_trigger;  // the most weight one literal can make true in it
        bool queued;         // whether it is in queue_
    };
    static constexpr std::uint32_t kNoFeed = ~std::uint32_t{0};
    // The literal a soft clause is a unit on, or kNoLit.
    Lit unit_literal(ClauseId c) const {
        return !inst_.hard[c] && num_true_[c] == 0 && num_false_[c] + 1 == size_[c]
                   ? static_cast<Lit>(open_sum_[c])
                   : kNoLit;
    }
    void add_unit_weight(Lit l, Weight delta);
    // Moves a clause's unit weight after its counters changed.
    void update_unit(ClauseId c, Lit before) {
        const Lit after = unit_literal(c);
        if (before == after) return;
        if (before != kNoLit) add_unit_weight(before, -inst_.weight[c]);
        if (after != kNoLit) add_unit_weight(after, inst_.weight[c]);
    }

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

    // The sum of the codes of each clause's unassigned literals.
    std::vector<std::uint64_t> open_sum_;
    std::vector<Weight> unit_weight_;
    Weight cancelled_ = 0;

    // The constraint stack. feed_head_[c] is the most recent feed of clause c.
    std::vector<Constraint> constraints_;
    std::vector<Feed> feeds_;
    std::vector<std::uint32_t> feed_head_;
    std::uint32_t num_violated_ = 0;

    // The running sum check: c(x) for every literal x, S and P.
    bool sum_check_ = false;
    std::vector<Weight> term_weight_;
    Weight sum_slack_ = 0;
    Weight sum_cancelled_ = 0;

    // Constraint propagation: the queue, and scratch arrays for the weight
    // each literal would make true.
    bool propagate_ = false;
    std::vector<ConstraintId> queue_;
    std::vector<Weight> trigger_weight_;
    std::vector<Lit> triggers_;
};

}  // namespace accusolver
