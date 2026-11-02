#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "instance.hpp"
#include "output.hpp"
#include "state.hpp"

namespace msolver {

struct SearchResult {
    Status status = Status::Unknown;  // Optimum or Unsatisfiable when the search ends
    Assignment assignment;            // an optimal assignment, for Optimum
    Weight score = 0;                 // its score
    std::uint64_t nodes = 0;          // search nodes, the root included
};

// Exact branch and bound, iterative, with chronological backtracking.
//
// At every node, the hard clauses are unit-propagated through the clause
// counters, and a falsified hard clause prunes the node. The UB is the trivial
// one: satisfied plus open soft weight. A node is pruned when UB <= LB, where
// LB is the score of the incumbent. The search branches on the first
// unassigned variable in index order and tries the value false first.
class Search {
public:
    explicit Search(const Instance& instance);

    // Starts the search with an incumbent, for example from local search. The
    // assignment must satisfy all hard clauses, and score must be its score.
    void set_incumbent(const Assignment& assignment, Weight score);

    // Runs the search to the end. on_improve, if set, is called with the cost
    // of every new incumbent the search finds.
    SearchResult run(const std::function<void(Weight cost)>& on_improve = {});

private:
    struct Frame {
        Var var;
        bool second_tried;
    };

    // Unit-propagates the hard clauses from trail position qhead_. Returns
    // false on a falsified hard clause.
    bool propagate();
    // Assigns the unit hard clauses of the instance and propagates them.
    bool propagate_root();
    void decide(Lit l);
    Var pick_var() const;

    const Instance& inst_;
    State state_;
    std::size_t qhead_ = 0;
    std::vector<Frame> stack_;
    Assignment initial_assignment_;
    Weight initial_score_ = -1;  // -1: no initial incumbent
};

}  // namespace msolver
