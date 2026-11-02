#include "search.hpp"

#include "check.hpp"

namespace msolver {

Search::Search(const Instance& instance) : inst_(instance), state_(instance) {}

void Search::set_incumbent(const Assignment& assignment, Weight score) {
    MSOLVER_CHECK(score >= 0);
    initial_assignment_ = assignment;
    initial_score_ = score;
}

bool Search::propagate() {
    while (qhead_ < state_.trail().size()) {
        const Lit l = state_.trail()[qhead_++];
        for (ClauseId c : state_.occurrences(negate(l))) {
            if (!inst_.hard[c] || state_.num_true(c) > 0) continue;
            const std::uint32_t open = state_.size(c) - state_.num_false(c);
            if (open == 0) return false;
            if (open == 1) {
                for (Lit u : inst_.clause(c)) {
                    if (state_.lit_value(u) == Value::Unassigned) {
                        state_.assign(u);
                        break;
                    }
                }
            }
        }
    }
    return !state_.hard_violated();
}

bool Search::propagate_root() {
    if (inst_.hard_conflict) return false;
    for (ClauseId c = 0; c < state_.num_clauses(); ++c) {
        if (!inst_.hard[c] || state_.size(c) != 1) continue;
        const Lit l = inst_.clause(c)[0];
        const Value v = state_.lit_value(l);
        if (v == Value::False) return false;
        if (v == Value::Unassigned) state_.assign(l);
    }
    return propagate();
}

void Search::decide(Lit l) {
    state_.new_decision_level();
    state_.assign(l);
    propagate();
}

Var Search::pick_var() const {
    // Variables are decided in index order, so every variable before the
    // last decision on the current path is assigned.
    Var v = stack_.empty() ? 0 : stack_.back().var + 1;
    while (state_.value(v) != Value::Unassigned) ++v;
    MSOLVER_CHECK(v < state_.num_vars());
    return v;
}

SearchResult Search::run(const std::function<void(Weight cost)>& on_improve) {
    SearchResult result;
    Weight lb = initial_score_;  // the incumbent's score; -1 while there is none
    result.assignment = initial_assignment_;
    const Weight total = inst_.total_soft_weight();
    if (!propagate_root()) {
        result.status = Status::Unsatisfiable;
        result.nodes = 1;
        return result;
    }
    for (;;) {
        ++result.nodes;
        // The current node: prune it, record a leaf, or branch.
        if (!state_.hard_violated() &&
            state_.satisfied_weight() + state_.open_weight() > lb) {
            if (state_.trail().size() == state_.num_vars()) {
                lb = state_.satisfied_weight();
                result.assignment.assign(state_.num_vars(), 0);
                for (Var v = 0; v < state_.num_vars(); ++v) {
                    result.assignment[v] = state_.value(v) == Value::True ? 1 : 0;
                }
                if (on_improve) on_improve(total - lb);
            } else {
                const Var v = pick_var();
                stack_.push_back({v, false});
                decide(make_lit(v, true));
                continue;
            }
        }
        // Backtrack to the deepest decision whose second value is untried.
        while (!stack_.empty() && stack_.back().second_tried) stack_.pop_back();
        if (stack_.empty()) break;
        Frame& frame = stack_.back();
        frame.second_tried = true;
        state_.backtrack(static_cast<int>(stack_.size()) - 1);
        qhead_ = state_.trail().size();
        decide(make_lit(frame.var, false));
    }
    state_.backtrack(0);
    if (lb >= 0) {
        result.status = Status::Optimum;
        result.score = lb;
    } else {
        result.status = Status::Unsatisfiable;
    }
    return result;
}

}  // namespace msolver
