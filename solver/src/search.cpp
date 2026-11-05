#include "search.hpp"

#include <algorithm>
#include <cmath>

#include "check.hpp"

namespace accusolver {

Search::Search(const Instance& instance, const SearchOptions& options)
    : inst_(instance),
      opt_(options),
      state_(instance),
      residual_(instance.weight),
      reason_(instance.num_vars, kNoClause),
      mark_(instance.num_clauses(), 0),
      inverse_powers_(static_cast<std::size_t>(instance.num_vars) + 1) {
    if (opt_.sum_check) state_.enable_sum_check();
    if (opt_.propagate) state_.enable_propagation();
    for (std::size_t d = 0; d < inverse_powers_.size(); ++d) {
        inverse_powers_[d] = std::ldexp(1.0, -static_cast<int>(std::min<std::size_t>(d, 2000)));
    }
}

void Search::set_incumbent(const Assignment& assignment, Weight score) {
    ACCUSOLVER_CHECK(score >= 0);
    initial_assignment_ = assignment;
    initial_score_ = score;
}

void Search::set_deadline(std::chrono::steady_clock::time_point deadline) {
    deadline_ = deadline;
    last_read_ = std::chrono::steady_clock::now();
}

bool Search::out_of_time() {
    if (!deadline_ || --countdown_ > 0) return false;
    const auto now = std::chrono::steady_clock::now();
    if (now >= *deadline_) return true;
    // Double the nodes between two reads while the reads come faster than
    // every millisecond, and halve them while they come slower.
    if (now - last_read_ < std::chrono::milliseconds(1)) {
        read_interval_ *= 2;
    } else if (read_interval_ > 1) {
        read_interval_ /= 2;
    }
    countdown_ = read_interval_;
    last_read_ = now;
    return false;
}

bool Search::propagate() {
    while (true) {
        while (qhead_ < state_.trail().size()) {
            const Lit l = state_.trail()[qhead_++];
            for (ClauseId c : state_.occurrences(negate(l))) {
                if (!inst_.hard[c] || state_.num_true(c) > 0) continue;
                const std::uint32_t open = state_.num_open(c);
                if (open == 0) return false;
                if (open == 1) {
                    state_.assign(state_.open_literal(c));
                    ++stats_.forced;
                }
            }
        }
        if (!opt_.propagate || state_.num_violated() > 0) break;
        implied_.clear();
        state_.implied_literals(implied_);
        bool assigned = false;
        for (Lit l : implied_) {
            // A literal that is already false means that a constraint is
            // violated now, which the node check sees.
            if (state_.lit_value(l) != Value::Unassigned) continue;
            state_.assign(l);
            ++stats_.forced_constraint;
            assigned = true;
        }
        if (!assigned) break;
    }
    return !state_.hard_violated();
}

bool Search::propagate_root() {
    if (inst_.hard_conflict) return false;
    for (Var v = 0; v < state_.num_vars(); ++v) {
        if (state_.occurrences(make_lit(v, false)).empty() &&
            state_.occurrences(make_lit(v, true)).empty()) {
            state_.assign(make_lit(v, true));
        }
    }
    for (ClauseId c = 0; c < state_.num_clauses(); ++c) {
        if (!inst_.hard[c] || state_.size(c) != 1) continue;
        const Lit l = inst_.clause(c)[0];
        const Value v = state_.lit_value(l);
        if (v == Value::False) return false;
        if (v == Value::Unassigned) state_.assign(l);
    }
    return propagate();
}

void Search::decide(Lit l, bool constrain) {
    state_.new_decision_level();
    state_.assign(l);
    if (constrain) {
        state_.add_constraint(constraint_rhs_, terms_);
        ++stats_.constraints;
    }
    const SampledTimer::Scope timing(propagate_timer_);
    propagate();
}

Var Search::pick_var() const {
    // Variables are decided in index order, so every variable before the
    // last decision on the current path is assigned.
    Var v = stack_.empty() ? 0 : stack_.back().var + 1;
    while (state_.value(v) != Value::Unassigned) ++v;
    ACCUSOLVER_CHECK(v < state_.num_vars());
    return v;
}

double Search::jeroslow_wang(Lit l) const {
    double j = 0.0;
    for (ClauseId c : state_.occurrences(l)) {
        if (inst_.hard[c] || state_.num_true(c) > 0) continue;
        j += static_cast<double>(inst_.weight[c]) * inverse_powers_[state_.num_open(c)];
    }
    return j;
}

Lit Search::preferred_literal(Var v) const {
    const Lit positive = make_lit(v, false);
    const Lit negative = make_lit(v, true);
    if (opt_.value == ValueOrder::False) return negative;
    return jeroslow_wang(negative) > jeroslow_wang(positive) ? negative : positive;
}

bool Search::make_constraint(Lit preferred) {
    const Lit other = negate(preferred);
    terms_.clear();
    Weight rhs = -1;  // strict: the flip must lose at least weight 1
    Weight total = 0;  // the weight of the terms
    for (ClauseId c : state_.occurrences(other)) {
        if (state_.num_true(c) > 0) continue;
        if (inst_.hard[c]) {
            ++stats_.skipped_hard;
            return false;
        }
        const Weight w = inst_.weight[c];
        rhs += w;
        if (state_.num_open(c) > 1) {
            const Lit lit = state_.num_open(c) == 2 ? state_.other_open_literal(c, other) : kNoLit;
            terms_.push_back({c, TermKind::TwoTrue, w, lit});
            total += w;
        }
    }
    rhs -= state_.unit_weight(preferred);
    for (ClauseId c : state_.occurrences(preferred)) {
        if (inst_.hard[c] || state_.num_true(c) > 0 || state_.num_open(c) == 1) continue;
        const Lit lit = state_.num_open(c) == 2 ? negate(state_.other_open_literal(c, preferred)) : kNoLit;
        terms_.push_back({c, TermKind::Falsified, inst_.weight[c], lit});
        total += inst_.weight[c];
    }
    if (total <= rhs) {
        ++stats_.skipped_satisfied;
        return false;
    }
    // A negative right-hand side empties the branch, as in unit clause
    // domination; the terms are not needed for that.
    if (rhs < 0) terms_.clear();
    constraint_rhs_ = rhs;
    return true;
}

ClauseId Search::simulate(std::size_t from) {
    while (from < state_.trail().size()) {
        const Lit l = state_.trail()[from++];
        for (ClauseId c : state_.occurrences(negate(l))) {
            if (!active(c) || state_.num_true(c) > 0) continue;
            const std::uint32_t open = state_.num_open(c);
            if (open == 0) return c;
            if (open == 1) {
                const Lit u = state_.open_literal(c);
                reason_[var_of(u)] = c;
                state_.assign(u);
            }
        }
    }
    return kNoClause;
}

ClauseId Search::simulate_units() {
    for (const auto& [lit, c] : units_) {
        if (residual_[c] == 0 || state_.num_true(c) > 0) continue;
        if (state_.num_open(c) == 0) return c;  // its literal is already false
        const std::size_t from = state_.trail().size();
        reason_[var_of(lit)] = c;
        state_.assign(lit);
        const ClauseId conflict = simulate(from);
        if (conflict != kNoClause) return conflict;
    }
    return kNoClause;
}

void Search::collect_subset(ClauseId conflict, int node_level) {
    std::vector<ClauseId> stack{conflict};
    if (mark_[conflict] != stamp_) {
        mark_[conflict] = stamp_;
        subset_.push_back(conflict);
    }
    while (!stack.empty()) {
        const ClauseId c = stack.back();
        stack.pop_back();
        for (Lit x : inst_.clause(c)) {
            if (state_.lit_value(x) != Value::False) continue;
            const Var v = var_of(x);
            if (state_.level(v) <= node_level) continue;  // set by the search itself
            const ClauseId r = reason_[v];
            if (r == kNoClause || mark_[r] == stamp_) continue;
            mark_[r] = stamp_;
            subset_.push_back(r);
            stack.push_back(r);
        }
    }
}

Weight Search::split_subset() {
    Weight m = -1;
    for (ClauseId c : subset_) {
        if (!inst_.hard[c] && (m < 0 || residual_[c] < m)) m = residual_[c];
    }
    ACCUSOLVER_CHECK(m > 0);
    for (ClauseId c : subset_) {
        if (!inst_.hard[c]) reduce(c, m);
    }
    ++stats_.subsets;
    return m;
}

Weight Search::subset_reduction(Weight needed) {
    const int node_level = state_.decision_level();
    Weight total = 0;

    // The soft units at this node. Unit cancellation already used
    // min(u+, u-) of the units of each variable, so that much residual
    // weight is taken from both sides first.
    units_.clear();
    for (ClauseId c = 0; c < state_.num_clauses(); ++c) {
        if (!inst_.hard[c] && state_.num_true(c) == 0 && state_.num_open(c) == 1) {
            units_.push_back({state_.open_literal(c), c});
        }
    }
    std::sort(units_.begin(), units_.end());
    for (std::size_t i = 0; i < units_.size();) {
        const Var y = var_of(units_[i].first);
        std::size_t j = i;
        while (j < units_.size() && var_of(units_[j].first) == y) ++j;
        const Weight cancelled = std::min(state_.unit_weight(make_lit(y, false)),
                                          state_.unit_weight(make_lit(y, true)));
        for (const bool negative : {false, true}) {
            Weight left = cancelled;
            for (std::size_t k = i; k < j && left > 0; ++k) {
                if (is_negative(units_[k].first) != negative) continue;
                const Weight take = std::min(left, residual_[units_[k].second]);
                reduce(units_[k].second, take);
                left -= take;
            }
        }
        i = j;
    }

    // Simulated unit propagation: each conflict gives an inconsistent subset.
    while (total < needed) {
        state_.new_decision_level();
        const ClauseId conflict = simulate_units();
        if (conflict == kNoClause) {
            state_.backtrack(node_level);
            break;
        }
        ++stamp_;
        subset_.clear();
        collect_subset(conflict, node_level);
        total += split_subset();
        state_.backtrack(node_level);
    }

    // Failed literals: if both values of x lead to a conflict, the union of
    // the two subsets is inconsistent.
    if (opt_.ub == UbMode::Failed && total < needed) {
        bool rebuild = true;
        for (Var x = 0; x < state_.num_vars() && total < needed; ++x) {
            if (rebuild) {
                state_.backtrack(node_level);
                state_.new_decision_level();
                if (simulate_units() != kNoClause) break;  // cannot happen after the loop above
                rebuild = false;
            }
            if (state_.value(x) != Value::Unassigned) continue;
            const int units_level = state_.decision_level();
            ++stamp_;
            subset_.clear();
            bool failed = true;
            for (const bool negative : {false, true}) {
                state_.new_decision_level();
                const std::size_t from = state_.trail().size();
                reason_[x] = kNoClause;
                state_.assign(make_lit(x, negative));
                const ClauseId conflict = simulate(from);
                if (conflict != kNoClause) collect_subset(conflict, node_level);
                state_.backtrack(units_level);
                if (conflict == kNoClause) {
                    failed = false;
                    break;
                }
            }
            if (failed) {
                total += split_subset();
                rebuild = true;  // the units may have lost residual weight
            }
        }
        state_.backtrack(node_level);
    }

    for (ClauseId c : touched_) residual_[c] = inst_.weight[c];
    touched_.clear();
    return total;
}

Weight Search::node_ub(Weight lb) {
    Weight ub = state_.satisfied_weight() + state_.open_weight();
    if (opt_.ub >= UbMode::Units) ub -= state_.cancelled_weight();
    if (ub > lb && opt_.ub >= UbMode::Subsets && (opt_.ub_gate == 0 || ub - lb <= opt_.ub_gate)) {
        ub -= subset_reduction(ub - lb);
    }
    return ub;
}

Weight Search::ub_after(const std::vector<Lit>& decisions) {
    Weight ub = -1;
    if (propagate_root()) {
        bool ok = true;
        for (Lit l : decisions) {
            const Value v = state_.lit_value(l);
            if (v == Value::False) ok = false;
            if (v != Value::Unassigned || !ok) continue;
            decide(l);
            if (state_.hard_violated()) ok = false;
        }
        if (ok && !state_.hard_violated()) ub = node_ub(-1);
    }
    state_.backtrack(0);
    qhead_ = state_.trail().size();
    return ub;
}

SearchResult Search::run(const std::function<void(Weight cost)>& on_improve) {
    SearchResult result;
    Weight lb = initial_score_;  // the incumbent's score; -1 while there is none
    result.assignment = initial_assignment_;
    const Weight total = inst_.total_soft_weight();
    const bool root_ok = propagate_root();
    bool stopped = false;
    for (bool first = true; root_ok || first; first = false) {
        if (out_of_time()) {
            stopped = true;
            break;
        }
        ++stats_.nodes;
        const int depth = state_.decision_level();
        stats_.max_depth = std::max(stats_.max_depth, static_cast<std::uint64_t>(depth));
        // The current node: prune it, record a leaf, or branch. Without an
        // incumbent (lb < 0) no bound can prune.
        bool prune = true;
        if (!root_ok || state_.hard_violated()) {
            ++stats_.prunes_hard;
        } else if (state_.num_violated() > 0) {
            ++stats_.prunes_constraint;
        } else if (opt_.sum_check && state_.sum_violated()) {
            ++stats_.prunes_sum;
        } else if (lb >= 0) {
            const SampledTimer::Scope timing(ub_timer_);
            Weight ub = state_.satisfied_weight() + state_.open_weight();
            if (opt_.ub >= UbMode::Units) ub -= state_.cancelled_weight();
            if (ub <= lb) {
                ++stats_.prunes_ub;
            } else if (opt_.ub >= UbMode::Subsets && (opt_.ub_gate == 0 || ub - lb <= opt_.ub_gate) &&
                       ub - subset_reduction(ub - lb) <= lb) {
                ++stats_.prunes_subsets;
            } else {
                prune = false;
            }
        } else {
            prune = false;
        }
        if (!prune) {
            if (state_.trail().size() == state_.num_vars()) {
                lb = state_.satisfied_weight();
                result.assignment.assign(state_.num_vars(), 0);
                for (Var v = 0; v < state_.num_vars(); ++v) {
                    result.assignment[v] = state_.value(v) == Value::True ? 1 : 0;
                }
                ++stats_.improvements;
                if (on_improve) on_improve(total - lb);
            } else {
                const Var v = pick_var();
                const Lit first = preferred_literal(v);
                stack_.push_back({v, first, false});
                ++stats_.internal;
                decide(first);
                continue;
            }
        }
        // A terminal node at depth d closes 2^-d of the assignments.
        stats_.progress += inverse_powers_[static_cast<std::size_t>(depth)];
        if (!root_ok) break;
        // Backtrack to the deepest decision whose second value is untried.
        while (!stack_.empty() && stack_.back().second_tried) stack_.pop_back();
        if (stack_.empty()) break;
        Frame& frame = stack_.back();
        frame.second_tried = true;
        state_.backtrack(static_cast<int>(stack_.size()) - 1);
        qhead_ = state_.trail().size();
        // C(v) comes from the node's state, before the second value is set.
        const bool constrain = opt_.prune && make_constraint(frame.first);
        decide(negate(frame.first), constrain);
    }
    state_.backtrack(0);
    stack_.clear();
    stats_.time_ub = ub_timer_.seconds();
    stats_.time_propagate = propagate_timer_.seconds();
    result.stats = stats_;
    if (stopped) {
        result.status = Status::Unknown;
        result.score = lb;
    } else if (lb >= 0) {
        result.status = Status::Optimum;
        result.score = lb;
    } else {
        result.status = Status::Unsatisfiable;
    }
    return result;
}

}  // namespace accusolver
