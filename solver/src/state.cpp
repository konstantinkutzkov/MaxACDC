#include "state.hpp"

#include <algorithm>

#include "check.hpp"

namespace msolver {

State::State(const Instance& instance)
    : inst_(instance),
      values_(instance.num_vars, Value::Unassigned),
      level_(instance.num_vars, 0),
      num_true_(instance.num_clauses(), 0),
      num_false_(instance.num_clauses(), 0),
      open_sum_(instance.num_clauses(), 0),
      unit_weight_(2 * static_cast<std::size_t>(instance.num_vars), 0) {
    const std::size_t m = inst_.num_clauses();
    size_.resize(m);
    // Occurrence lists in two passes: count, then fill.
    occ_start_.assign(2 * static_cast<std::size_t>(inst_.num_vars) + 1, 0);
    for (ClauseId c = 0; c < m; ++c) {
        size_[c] = inst_.start[c + 1] - inst_.start[c];
        for (Lit l : inst_.clause(c)) {
            ++occ_start_[l + 1];
            open_sum_[c] += l;
        }
    }
    for (std::size_t l = 1; l < occ_start_.size(); ++l) occ_start_[l] += occ_start_[l - 1];
    occ_.resize(inst_.lits.size());
    std::vector<std::uint32_t> fill(occ_start_.begin(), occ_start_.end() - 1);
    for (ClauseId c = 0; c < m; ++c) {
        for (Lit l : inst_.clause(c)) occ_[fill[l]++] = c;
    }
    satisfied_ = inst_.satisfied_constant;
    falsified_ = inst_.falsified_constant;
    for (Weight w : inst_.weight) open_ += w;
    for (ClauseId c = 0; c < m; ++c) update_unit(c, kNoLit);  // soft clauses of size 1
}

void State::add_unit_weight(Lit l, Weight delta) {
    const Var y = var_of(l);
    const Weight before = std::min(unit_weight_[2 * y], unit_weight_[2 * y + 1]);
    unit_weight_[l] += delta;
    cancelled_ += std::min(unit_weight_[2 * y], unit_weight_[2 * y + 1]) - before;
}

void State::new_decision_level() { trail_lim_.push_back(static_cast<std::uint32_t>(trail_.size())); }

void State::assign(Lit l) {
    const Var v = var_of(l);
    MSOLVER_CHECK(values_[v] == Value::Unassigned);
    values_[v] = is_negative(l) ? Value::False : Value::True;
    level_[v] = decision_level();
    trail_.push_back(l);
    for (ClauseId c : occurrences(l)) {
        const Lit unit_before = unit_literal(c);
        // The clause was open: it contains the unassigned literal l.
        if (num_true_[c]++ == 0 && !inst_.hard[c]) {
            open_ -= inst_.weight[c];
            satisfied_ += inst_.weight[c];
        }
        open_sum_[c] -= l;
        update_unit(c, unit_before);
        MSOLVER_CHECK(num_true_[c] + num_false_[c] <= size_[c]);
    }
    const Lit nl = negate(l);
    for (ClauseId c : occurrences(nl)) {
        const Lit unit_before = unit_literal(c);
        if (++num_false_[c] == size_[c] && num_true_[c] == 0) {
            if (inst_.hard[c]) {
                ++num_falsified_hard_;
            } else {
                open_ -= inst_.weight[c];
                falsified_ += inst_.weight[c];
            }
        }
        open_sum_[c] -= nl;
        update_unit(c, unit_before);
        MSOLVER_CHECK(num_true_[c] + num_false_[c] <= size_[c]);
    }
}

void State::unassign(Lit l) {
    const Var v = var_of(l);
    MSOLVER_CHECK(lit_value(l) == Value::True);
    for (ClauseId c : occurrences(l)) {
        MSOLVER_CHECK(num_true_[c] > 0);
        const Lit unit_before = unit_literal(c);
        if (--num_true_[c] == 0 && !inst_.hard[c]) {
            satisfied_ -= inst_.weight[c];
            open_ += inst_.weight[c];
        }
        open_sum_[c] += l;
        update_unit(c, unit_before);
    }
    const Lit nl = negate(l);
    for (ClauseId c : occurrences(nl)) {
        MSOLVER_CHECK(num_false_[c] > 0);
        const Lit unit_before = unit_literal(c);
        if (num_false_[c]-- == size_[c] && num_true_[c] == 0) {
            if (inst_.hard[c]) {
                --num_falsified_hard_;
            } else {
                falsified_ -= inst_.weight[c];
                open_ += inst_.weight[c];
            }
        }
        open_sum_[c] += nl;
        update_unit(c, unit_before);
    }
    values_[v] = Value::Unassigned;
}

void State::backtrack(int level) {
    MSOLVER_CHECK(level >= 0 && level <= decision_level());
    if (level == decision_level()) return;
    const std::uint32_t target = trail_lim_[static_cast<std::size_t>(level)];
    while (trail_.size() > target) {
        unassign(trail_.back());
        trail_.pop_back();
    }
    trail_lim_.resize(static_cast<std::size_t>(level));
}

bool State::consistent() const {
    bool ok = true;
    // The trail: every assigned variable exactly once, with the right level.
    std::vector<std::uint8_t> on_trail(inst_.num_vars, 0);
    std::size_t lim = 0;
    for (std::size_t pos = 0; pos < trail_.size(); ++pos) {
        while (lim < trail_lim_.size() && trail_lim_[lim] <= pos) ++lim;
        const Lit l = trail_[pos];
        const Var v = var_of(l);
        if (on_trail[v] || lit_value(l) != Value::True || level_[v] != static_cast<int>(lim)) ok = false;
        on_trail[v] = 1;
    }
    for (Var v = 0; v < inst_.num_vars; ++v) {
        if ((values_[v] != Value::Unassigned) != (on_trail[v] != 0)) ok = false;
    }
    for (std::size_t k = 1; k < trail_lim_.size(); ++k) {
        if (trail_lim_[k - 1] > trail_lim_[k]) ok = false;
    }
    if (!trail_lim_.empty() && trail_lim_.back() > trail_.size()) ok = false;

    // The counters, weights and unit weights, recomputed from the assignment.
    Weight satisfied = inst_.satisfied_constant;
    Weight falsified = inst_.falsified_constant;
    Weight open = 0;
    std::uint32_t falsified_hard = 0;
    std::vector<Weight> unit_weight(unit_weight_.size(), 0);
    for (ClauseId c = 0; c < num_clauses(); ++c) {
        std::uint32_t t = 0;
        std::uint32_t f = 0;
        std::uint64_t open_sum = 0;
        Lit last_open = kNoLit;
        for (Lit l : inst_.clause(c)) {
            const Value value = lit_value(l);
            if (value == Value::True) ++t;
            if (value == Value::False) ++f;
            if (value == Value::Unassigned) {
                open_sum += l;
                last_open = l;
            }
        }
        if (t != num_true_[c] || f != num_false_[c] || open_sum != open_sum_[c]) ok = false;
        const bool is_false = (t == 0 && f == size_[c]);
        if (inst_.hard[c]) {
            if (is_false) ++falsified_hard;
        } else if (t > 0) {
            satisfied += inst_.weight[c];
        } else if (is_false) {
            falsified += inst_.weight[c];
        } else {
            open += inst_.weight[c];
            if (f + 1 == size_[c]) unit_weight[last_open] += inst_.weight[c];
        }
    }
    if (satisfied != satisfied_ || falsified != falsified_ || open != open_) ok = false;
    if (falsified_hard != num_falsified_hard_) ok = false;
    if (unit_weight != unit_weight_) ok = false;
    Weight cancelled = 0;
    for (Var y = 0; y < inst_.num_vars; ++y) {
        cancelled += std::min(unit_weight[2 * y], unit_weight[2 * y + 1]);
    }
    if (cancelled != cancelled_) ok = false;
    return ok;
}

}  // namespace msolver
