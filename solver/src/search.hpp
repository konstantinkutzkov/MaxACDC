#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include "instance.hpp"
#include "output.hpp"
#include "state.hpp"
#include "timer.hpp"

namespace accusolver {

// How strong the UB is (T08). Each mode includes the previous ones.
enum class UbMode {
    Trivial,  // satisfied plus open soft weight
    Units,    // minus unit clause cancellation (Lemma 2.1)
    Subsets,  // minus disjoint inconsistent subsets from simulated unit propagation
    Failed,   // minus further inconsistent subsets from failed literals
};

// The value tried first at a branch, called the preferred value (T12).
enum class ValueOrder {
    False,         // v = 0
    JeroslowWang,  // the literal with the larger weighted Jeroslow-Wang score; ties: v = 1
};

struct SearchOptions {
    UbMode ub = UbMode::Failed;
    // Look for inconsistent subsets only if the cheaper UB exceeds LB by at
    // most this weight; 0 means at every node.
    Weight ub_gate = 0;
    ValueOrder value = ValueOrder::False;
    // Add the pruning constraint C(v) on the branch of the nonpreferred value.
    bool prune = false;
    // Also prune when the sum of the constraints cannot be satisfied (T14).
    bool sum_check = false;
    // Assign the literals that the constraints imply (T13).
    bool propagate = false;
};

// Counters of one search (T10). Every node is either internal (it branches
// into two children) or terminal (a hard conflict, a violated pruning
// constraint, the sum check, a prune by the UB, or a leaf that improves the
// incumbent), so terminal = internal + 1.
struct SearchStats {
    std::uint64_t nodes = 0;              // search nodes, the root included
    std::uint64_t internal = 0;           // nodes that branched
    std::uint64_t prunes_hard = 0;        // nodes with a falsified hard clause
    std::uint64_t prunes_constraint = 0;  // nodes that violate a pruning constraint
    std::uint64_t prunes_sum = 0;         // nodes pruned by the sum check
    std::uint64_t prunes_ub = 0;          // nodes pruned by the UB before the subset search
    std::uint64_t prunes_subsets = 0;     // nodes pruned only after the subset search
    std::uint64_t improvements = 0;       // leaves that improved the incumbent
    std::uint64_t forced = 0;             // literals forced by hard-clause propagation
    std::uint64_t forced_constraint = 0;  // literals forced by the pruning constraints
    std::uint64_t subsets = 0;            // inconsistent subsets found for the UB
    std::uint64_t max_depth = 0;          // the deepest decision level
    // Pruning constraints added, and the ones not added because the flip
    // could falsify a hard clause or because no completion can violate them.
    std::uint64_t constraints = 0;
    std::uint64_t skipped_hard = 0;
    std::uint64_t skipped_satisfied = 0;
    // The closed fraction of the 2^n assignments: a terminal node at depth d
    // closes 2^-d of them. It reaches 1 when the search ends.
    double progress = 0.0;
    // Estimated seconds in the UB computation and in hard-clause propagation.
    double time_ub = 0.0;
    double time_propagate = 0.0;
};

struct SearchResult {
    // Optimum or Unsatisfiable when the search ends, Unknown when it stops at
    // the deadline (Search::set_deadline).
    Status status = Status::Unknown;
    // An optimal assignment for Optimum. For Unknown, the best assignment found
    // so far, if there is one.
    Assignment assignment;
    Weight score = 0;  // its score; -1 for Unknown without an assignment
    SearchStats stats;
};

// Exact branch and bound, iterative, with chronological backtracking.
//
// At every node, the hard clauses are unit-propagated through the clause
// counters, and a falsified hard clause prunes the node. A node is also
// pruned when UB <= LB, where LB is the score of the incumbent and the UB is
// set by SearchOptions::ub. Variables that occur in no clause are set at the
// root. The search branches on the first unassigned variable in index order
// and tries the preferred value first (SearchOptions::value).
//
// With SearchOptions::prune, the branch on the nonpreferred value of v gets
// the pruning constraint C(v): below it, only the completions for which that
// value satisfies strictly more soft weight than the preferred one are
// needed. A node that violates a constraint is pruned. An optimum survives:
// take the optimal assignment that comes first in the depth-first order with
// the preferred branches first. If it violated some C(v), flipping v would
// give an optimal assignment that follows the same path down to v and then
// takes the preferred branch, so it would come earlier. The flip must keep
// the hard clauses satisfied, which make_constraint checks. With
// SearchOptions::sum_check, a node is also pruned when the sum of the
// constraints shows that no completion satisfies all of them
// (State::sum_violated). With SearchOptions::propagate, the literals that the
// constraints imply are assigned along with the hard-clause propagation
// (State::implied_literals). A completion that disagrees with such a literal
// violates a constraint on its path, so the argument above still applies.
class Search {
public:
    explicit Search(const Instance& instance, const SearchOptions& options = {});

    // Starts the search with an incumbent, for example from local search. The
    // assignment must satisfy all hard clauses, and score must be its score.
    void set_incumbent(const Assignment& assignment, Weight score);

    // Makes run stop at the deadline, with status Unknown (T18). Its
    // statistics then show how far the search got.
    void set_deadline(std::chrono::steady_clock::time_point deadline);

    // Runs the search to the end, or to the deadline. on_improve, if set, is
    // called with the cost of every new incumbent the search finds.
    SearchResult run(const std::function<void(Weight cost)>& on_improve = {});

    // For tests, on a fresh Search: the full UB at the node reached by
    // deciding the given literals in order, with propagation. Returns -1 if a
    // decision is already false or a hard clause is falsified.
    Weight ub_after(const std::vector<Lit>& decisions);

private:
    struct Frame {
        Var var;
        Lit first;  // the preferred literal, tried first
        bool second_tried;
    };
    static constexpr ClauseId kNoClause = ~ClauseId{0};

    // True once the deadline has passed. Reads the clock about every
    // millisecond, not at every node.
    bool out_of_time();
    // Unit-propagates the hard clauses from trail position qhead_ and, with
    // SearchOptions::propagate, assigns the literals the constraints imply,
    // until nothing changes. Returns false on a falsified hard clause; a
    // violated constraint just ends the propagation.
    bool propagate();
    // Sets the variables that occur in no clause, assigns the unit hard
    // clauses, and propagates.
    bool propagate_root();
    // Opens a decision level, assigns l, adds the pruning constraint prepared
    // by make_constraint if constrain is set, and propagates. The constraint
    // comes after l, so that the literals that can still trigger its terms
    // are known when it is added.
    void decide(Lit l, bool constrain = false);
    Var pick_var() const;
    // The literal of v that is tried first.
    Lit preferred_literal(Var v) const;
    // J(l): the sum of w * 2^-(unassigned literals) over the open soft clauses
    // that contain l. Under a uniformly random completion, making l true gains
    // 2 (J(l) - J(-l)) in expectation over making it false.
    double jeroslow_wang(Lit l) const;
    // Prepares C(v) at the current node for the branch on which the literal
    // p = preferred is false and n = -p is true. Every completion below that
    // branch must satisfy
    //   sum of w * [D false] over the open soft clauses (p | D)
    //   + sum of w * [E true] over the open soft clauses (n | E)
    //   <= (weight of the open soft clauses with n)
    //      - (weight of the soft units on p) - 1,
    // which says that flipping v to the preferred value loses weight. Terms
    // decided at the node are left out: a unit on p moves to the right-hand
    // side, and a unit on n has [E true] = 0. A term whose clause has exactly
    // one more unassigned literal x equals a literal for the sum check: -x for
    // a D-term, x for an E-term. Returns false if the constraint
    // is not worth adding: when an open hard clause contains n, flipping v
    // could falsify it and the argument above fails, and when the terms
    // cannot exceed the right-hand side, no completion violates it.
    bool make_constraint(Lit preferred);

    // The UB at the current node, which must satisfy the hard clauses. The
    // computation may stop early once the UB is at most lb.
    Weight node_ub(Weight lb);
    // The UB reduction from inconsistent subsets at the current node, on top
    // of unit cancellation. Stops as soon as it reaches `needed`.
    Weight subset_reduction(Weight needed);
    // Simulated unit propagation from trail position `from`: hard clauses and
    // soft clauses with residual weight propagate. Returns the falsified
    // clause, or kNoClause.
    ClauseId simulate(std::size_t from);
    // Assigns the literals of the soft units with residual weight, and
    // propagates. Returns the falsified clause, or kNoClause.
    ClauseId simulate_units();
    // Adds to subset_ the conflict clause and, recursively, the reasons of
    // its false literals that were set in the simulation (above node_level).
    void collect_subset(ClauseId conflict, int node_level);
    // Subtracts the smallest residual weight of the soft clauses in subset_
    // from each of them, and returns it.
    Weight split_subset();
    bool active(ClauseId c) const { return inst_.hard[c] || residual_[c] > 0; }
    void reduce(ClauseId c, Weight m) {
        if (residual_[c] == inst_.weight[c]) touched_.push_back(c);
        residual_[c] -= m;
    }

    const Instance& inst_;
    SearchOptions opt_;
    State state_;
    std::size_t qhead_ = 0;
    std::vector<Frame> stack_;
    Assignment initial_assignment_;
    Weight initial_score_ = -1;  // -1: no initial incumbent

    // Scratch data of the subset UB.
    std::vector<Weight> residual_;  // residual soft weight of each clause
    std::vector<ClauseId> touched_;  // clauses whose residual weight changed
    std::vector<ClauseId> reason_;   // the clause that forced a simulated literal
    std::vector<std::uint32_t> mark_;
    std::uint32_t stamp_ = 0;
    std::vector<ClauseId> subset_;
    std::vector<std::pair<Lit, ClauseId>> units_;

    // The pruning constraint prepared by make_constraint.
    std::vector<Term> terms_;
    Weight constraint_rhs_ = 0;
    std::vector<Lit> implied_;  // scratch for constraint propagation

    // The deadline of run, if any, and the clock reads that check it.
    std::optional<std::chrono::steady_clock::time_point> deadline_;
    std::chrono::steady_clock::time_point last_read_;
    std::uint64_t read_interval_ = 1;  // nodes between two clock reads
    std::uint64_t countdown_ = 1;      // nodes until the next read

    SearchStats stats_;
    SampledTimer ub_timer_;
    SampledTimer propagate_timer_;
    std::vector<double> inverse_powers_;  // 2^-d for every possible depth d
};

}  // namespace accusolver
