#pragma once

#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include "instance.hpp"
#include "output.hpp"
#include "state.hpp"
#include "timer.hpp"

namespace msolver {

// How strong the UB is (T08). Each mode includes the previous ones.
enum class UbMode {
    Trivial,  // satisfied plus open soft weight
    Units,    // minus unit clause cancellation (Lemma 2.1)
    Subsets,  // minus disjoint inconsistent subsets from simulated unit propagation
    Failed,   // minus further inconsistent subsets from failed literals
};

struct SearchOptions {
    UbMode ub = UbMode::Units;
    // Look for inconsistent subsets only if the cheaper UB exceeds LB by at
    // most this weight; 0 means at every node.
    Weight ub_gate = 0;
};

// Counters of one search (T10). Every node is either internal (it branches
// into two children) or terminal (a hard conflict, a prune by the UB, or a
// leaf that improves the incumbent), so terminal = internal + 1.
struct SearchStats {
    std::uint64_t nodes = 0;           // search nodes, the root included
    std::uint64_t internal = 0;        // nodes that branched
    std::uint64_t prunes_hard = 0;     // nodes with a falsified hard clause
    std::uint64_t prunes_ub = 0;       // nodes pruned by the UB before the subset search
    std::uint64_t prunes_subsets = 0;  // nodes pruned only after the subset search
    std::uint64_t improvements = 0;    // leaves that improved the incumbent
    std::uint64_t forced = 0;          // literals forced by hard-clause propagation
    std::uint64_t subsets = 0;         // inconsistent subsets found for the UB
    std::uint64_t max_depth = 0;       // the deepest decision level
    // The closed fraction of the 2^n assignments: a terminal node at depth d
    // closes 2^-d of them. It reaches 1 when the search ends.
    double progress = 0.0;
    // Estimated seconds in the UB computation and in hard-clause propagation.
    double time_ub = 0.0;
    double time_propagate = 0.0;
};

struct SearchResult {
    Status status = Status::Unknown;  // Optimum or Unsatisfiable when the search ends
    Assignment assignment;            // an optimal assignment, for Optimum
    Weight score = 0;                 // its score
    SearchStats stats;
};

// Exact branch and bound, iterative, with chronological backtracking.
//
// At every node, the hard clauses are unit-propagated through the clause
// counters, and a falsified hard clause prunes the node. A node is also
// pruned when UB <= LB, where LB is the score of the incumbent and the UB is
// set by SearchOptions::ub. Variables that occur in no clause are set at the
// root. The search branches on the first unassigned variable in index order
// and tries the value false first.
class Search {
public:
    explicit Search(const Instance& instance, const SearchOptions& options = {});

    // Starts the search with an incumbent, for example from local search. The
    // assignment must satisfy all hard clauses, and score must be its score.
    void set_incumbent(const Assignment& assignment, Weight score);

    // Runs the search to the end. on_improve, if set, is called with the cost
    // of every new incumbent the search finds.
    SearchResult run(const std::function<void(Weight cost)>& on_improve = {});

    // For tests, on a fresh Search: the full UB at the node reached by
    // deciding the given literals in order, with propagation. Returns -1 if a
    // decision is already false or a hard clause is falsified.
    Weight ub_after(const std::vector<Lit>& decisions);

private:
    struct Frame {
        Var var;
        bool second_tried;
    };
    static constexpr ClauseId kNoClause = ~ClauseId{0};

    // Unit-propagates the hard clauses from trail position qhead_. Returns
    // false on a falsified hard clause.
    bool propagate();
    // Sets the variables that occur in no clause, assigns the unit hard
    // clauses, and propagates.
    bool propagate_root();
    void decide(Lit l);
    Var pick_var() const;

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

    SearchStats stats_;
    SampledTimer ub_timer_;
    SampledTimer propagate_timer_;
    std::vector<double> inverse_powers_;  // 2^-d for every possible depth d
};

}  // namespace msolver
