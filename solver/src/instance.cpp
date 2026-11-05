#include "instance.hpp"

#include <algorithm>

#include "check.hpp"

namespace accusolver {

std::size_t Instance::num_hard() const {
    return static_cast<std::size_t>(std::count(hard.begin(), hard.end(), std::uint8_t{1}));
}

Weight Instance::total_soft_weight() const {
    Weight total = satisfied_constant + falsified_constant;
    for (Weight w : weight) total += w;
    return total;
}

void Instance::add_clause(std::vector<Lit>& clause_lits, Weight w, bool is_hard) {
    ACCUSOLVER_CHECK(w >= 0);
    if (!is_hard && w == 0) return;
    std::sort(clause_lits.begin(), clause_lits.end());
    clause_lits.erase(std::unique(clause_lits.begin(), clause_lits.end()), clause_lits.end());
    // After sorting, the literals 2v and 2v + 1 of a variable are adjacent.
    for (std::size_t k = 1; k < clause_lits.size(); ++k) {
        if (clause_lits[k] == negate(clause_lits[k - 1])) {
            if (!is_hard) satisfied_constant += w;
            return;
        }
    }
    if (clause_lits.empty()) {
        if (is_hard) {
            hard_conflict = true;
        } else {
            falsified_constant += w;
        }
        return;
    }
    for (Lit l : clause_lits) num_vars = std::max(num_vars, var_of(l) + 1);
    lits.insert(lits.end(), clause_lits.begin(), clause_lits.end());
    start.push_back(static_cast<std::uint32_t>(lits.size()));
    weight.push_back(is_hard ? 0 : w);
    hard.push_back(is_hard ? 1 : 0);
}

Evaluation evaluate(const Instance& instance, const Assignment& assignment) {
    ACCUSOLVER_CHECK(assignment.size() >= instance.num_vars);
    Evaluation e;
    e.hard_satisfied = !instance.hard_conflict;
    e.score = instance.satisfied_constant;
    e.cost = instance.falsified_constant;
    for (std::size_t i = 0; i < instance.num_clauses(); ++i) {
        bool satisfied = false;
        for (Lit l : instance.clause(i)) {
            if ((assignment[var_of(l)] != 0) != is_negative(l)) {
                satisfied = true;
                break;
            }
        }
        if (instance.hard[i]) {
            if (!satisfied) e.hard_satisfied = false;
        } else if (satisfied) {
            e.score += instance.weight[i];
        } else {
            e.cost += instance.weight[i];
        }
    }
    return e;
}

}  // namespace accusolver
