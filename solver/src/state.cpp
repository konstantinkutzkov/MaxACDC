#include "state.hpp"

#include <algorithm>

#include "check.hpp"

namespace accusolver {

State::State(const Instance& instance)
    : inst_(instance),
      values_(instance.num_vars, Value::Unassigned),
      level_(instance.num_vars, 0),
      num_true_(instance.num_clauses(), 0),
      num_false_(instance.num_clauses(), 0),
      open_sum_(instance.num_clauses(), 0),
      unit_weight_(2 * static_cast<std::size_t>(instance.num_vars), 0),
      feed_head_(instance.num_clauses(), kNoFeed) {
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
    ACCUSOLVER_CHECK(values_[v] == Value::Unassigned);
    values_[v] = is_negative(l) ? Value::False : Value::True;
    level_[v] = decision_level();
    trail_.push_back(l);
    const bool terms = !feeds_.empty();  // whether any clause feeds a constraint
    for (ClauseId c : occurrences(l)) {
        const Lit unit_before = unit_literal(c);
        // The clause was open: it contains the unassigned literal l.
        if (num_true_[c]++ == 0 && !inst_.hard[c]) {
            open_ -= inst_.weight[c];
            satisfied_ += inst_.weight[c];
        }
        open_sum_[c] -= l;
        update_unit(c, unit_before);
        if (terms && feed_head_[c] != kNoFeed) update_terms(c, num_true_[c] - 1, num_false_[c]);
        ACCUSOLVER_CHECK(num_true_[c] + num_false_[c] <= size_[c]);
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
        if (terms && feed_head_[c] != kNoFeed) update_terms(c, num_true_[c], num_false_[c] - 1);
        ACCUSOLVER_CHECK(num_true_[c] + num_false_[c] <= size_[c]);
    }
}

void State::unassign(Lit l) {
    const Var v = var_of(l);
    ACCUSOLVER_CHECK(lit_value(l) == Value::True);
    const bool terms = !feeds_.empty();  // whether any clause feeds a constraint
    for (ClauseId c : occurrences(l)) {
        ACCUSOLVER_CHECK(num_true_[c] > 0);
        const Lit unit_before = unit_literal(c);
        if (--num_true_[c] == 0 && !inst_.hard[c]) {
            satisfied_ -= inst_.weight[c];
            open_ += inst_.weight[c];
        }
        open_sum_[c] += l;
        update_unit(c, unit_before);
        if (terms && feed_head_[c] != kNoFeed) update_terms(c, num_true_[c] + 1, num_false_[c]);
    }
    const Lit nl = negate(l);
    for (ClauseId c : occurrences(nl)) {
        ACCUSOLVER_CHECK(num_false_[c] > 0);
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
        if (terms && feed_head_[c] != kNoFeed) update_terms(c, num_true_[c], num_false_[c] + 1);
    }
    values_[v] = Value::Unassigned;
}

void State::update_terms(ClauseId c, std::uint32_t true_before, std::uint32_t false_before) {
    const std::uint32_t t = num_true_[c];
    const std::uint32_t f = num_false_[c];
    for (std::uint32_t k = feed_head_[c]; k != kNoFeed; k = feeds_[k].next) {
        Feed& feed = feeds_[k];
        const TermState before = term_state(feed.kind, true_before, false_before, size_[c]);
        const TermState after = term_state(feed.kind, t, f, size_[c]);
        if (before == after) {
            // A Falsified term whose clause is down to one unassigned literal
            // can now be made true by a single literal.
            if (propagate_ && feed.kind == TermKind::Falsified && after == TermState::Open && t == 0 &&
                f == false_before + 1 && size_[c] - f == 1) {
                enqueue(feed.constraint);
            }
            continue;
        }
        ACCUSOLVER_CHECK(before == TermState::Open || after == TermState::Open);
        Constraint& con = constraints_[feed.constraint];
        const bool was_violated = con.slack < 0;
        const bool was_summed = con.slack < con.open;
        const Weight slack_before = con.slack;
        if (before == TermState::True) con.slack += feed.weight;
        if (after == TermState::True) con.slack -= feed.weight;
        if (before == TermState::Open) con.open -= feed.weight;
        if (after == TermState::Open) con.open += feed.weight;
        const bool violated = con.slack < 0;
        if (violated && !was_violated) ++num_violated_;
        if (!violated && was_violated) --num_violated_;
        if (propagate_ && after == TermState::True) enqueue(feed.constraint);
        if (!sum_check_) continue;
        if (was_summed) sum_slack_ += con.slack - slack_before;
        if (feed.in_sum && after != TermState::Open) {
            add_term_weight(feed.lit, -feed.weight);
            feed.in_sum = false;
        } else if (!feed.in_sum && was_summed && after == TermState::Open && feed.lit != kNoLit) {
            add_term_weight(feed.lit, feed.weight);
            feed.in_sum = true;
        }
        // A false term raises slack - open, and undoing it lowers it again,
        // so a constraint leaves the sum at most once on the way down.
        const bool summed = con.slack < con.open;
        if (summed != was_summed) sum_constraint(feed.constraint, summed);
    }
}

void State::enable_propagation() {
    ACCUSOLVER_CHECK(constraints_.empty());
    propagate_ = true;
    trigger_weight_.assign(2 * static_cast<std::size_t>(inst_.num_vars), 0);
}

void State::enqueue(ConstraintId k) {
    Constraint& con = constraints_[k];
    if (con.queued || con.slack < 0 || con.slack >= con.max_trigger || con.slack >= con.open) return;
    con.queued = true;
    queue_.push_back(k);
}

void State::implied_literals(std::vector<Lit>& implied) {
    while (!queue_.empty()) {
        const ConstraintId k = queue_.back();
        queue_.pop_back();
        Constraint& con = constraints_[k];
        con.queued = false;
        if (con.slack < 0 || con.slack >= con.open) continue;
        const std::size_t end = k + 1 < constraints_.size() ? constraints_[k + 1].first_feed : feeds_.size();
        for (std::size_t i = con.first_feed; i < end; ++i) {
            const Feed& feed = feeds_[i];
            const ClauseId c = feed.clause;
            if (term_state(feed.kind, num_true_[c], num_false_[c], size_[c]) != TermState::Open) continue;
            if (feed.kind == TermKind::TwoTrue) {
                if (num_true_[c] != 1) continue;
                for (Lit x : inst_.clause(c)) {
                    if (lit_value(x) == Value::Unassigned) add_trigger(x, feed.weight);
                }
            } else if (num_true_[c] == 0 && num_open(c) == 1) {
                add_trigger(negate(open_literal(c)), feed.weight);
            }
        }
        for (Lit x : triggers_) {
            if (trigger_weight_[x] > con.slack) implied.push_back(negate(x));
            trigger_weight_[x] = 0;
        }
        triggers_.clear();
    }
}

void State::enable_sum_check() {
    ACCUSOLVER_CHECK(constraints_.empty());
    sum_check_ = true;
    term_weight_.assign(2 * static_cast<std::size_t>(inst_.num_vars), 0);
}

void State::add_term_weight(Lit l, Weight delta) {
    const Var y = var_of(l);
    const Weight before = std::min(term_weight_[2 * y], term_weight_[2 * y + 1]);
    term_weight_[l] += delta;
    sum_cancelled_ += std::min(term_weight_[2 * y], term_weight_[2 * y + 1]) - before;
}

void State::sum_constraint(ConstraintId k, bool add) {
    const Constraint& con = constraints_[k];
    sum_slack_ += add ? con.slack : -con.slack;
    const std::size_t end = k + 1 < constraints_.size() ? constraints_[k + 1].first_feed : feeds_.size();
    for (std::size_t i = con.first_feed; i < end; ++i) {
        Feed& feed = feeds_[i];
        const ClauseId c = feed.clause;
        if (!add && feed.in_sum) {
            add_term_weight(feed.lit, -feed.weight);
            feed.in_sum = false;
        } else if (add && feed.lit != kNoLit &&
                   term_state(feed.kind, num_true_[c], num_false_[c], size_[c]) == TermState::Open) {
            ACCUSOLVER_CHECK(!feed.in_sum);
            add_term_weight(feed.lit, feed.weight);
            feed.in_sum = true;
        }
    }
}

ConstraintId State::add_constraint(Weight rhs, std::span<const Term> terms) {
    const auto id = static_cast<ConstraintId>(constraints_.size());
    Constraint con{rhs, rhs, 0, static_cast<std::uint32_t>(feeds_.size()), decision_level(), 0, false};
    for (const Term& term : terms) {
        ACCUSOLVER_CHECK(term.weight > 0 && term.clause < num_clauses());
        const ClauseId c = term.clause;
        ACCUSOLVER_CHECK(term.lit == kNoLit || var_of(term.lit) < inst_.num_vars);
        feeds_.push_back({c, id, term.weight, term.kind, feed_head_[c], term.lit, false});
        feed_head_[c] = static_cast<std::uint32_t>(feeds_.size() - 1);
        switch (term_state(term.kind, num_true_[c], num_false_[c], size_[c])) {
            case TermState::True: con.slack -= term.weight; break;
            case TermState::Open: con.open += term.weight; break;
            case TermState::False: break;
        }
    }
    if (propagate_) {
        // Below this point a term can only be made true by a literal that is
        // unassigned now: a TwoTrue term by one of its clause's literals, a
        // Falsified term by the negation of the last one.
        for (const Term& term : terms) {
            const ClauseId c = term.clause;
            if (term_state(term.kind, num_true_[c], num_false_[c], size_[c]) != TermState::Open) continue;
            for (Lit x : inst_.clause(c)) {
                if (lit_value(x) == Value::Unassigned) {
                    add_trigger(term.kind == TermKind::TwoTrue ? x : negate(x), term.weight);
                }
            }
        }
        for (Lit x : triggers_) {
            con.max_trigger = std::max(con.max_trigger, trigger_weight_[x]);
            trigger_weight_[x] = 0;
        }
        triggers_.clear();
    }
    if (con.slack < 0) ++num_violated_;
    constraints_.push_back(con);
    if (sum_check_ && con.slack < con.open) sum_constraint(id, true);
    if (propagate_) enqueue(id);
    return id;
}

void State::remove_last_constraint() {
    const Constraint& con = constraints_.back();
    if (con.slack < 0) --num_violated_;
    if (sum_check_ && con.slack < con.open) sum_constraint(static_cast<ConstraintId>(constraints_.size() - 1), false);
    // The constraints form a stack, so its feeds are the most recent ones of
    // their clauses.
    for (std::size_t k = feeds_.size(); k-- > con.first_feed;) {
        const Feed& feed = feeds_[k];
        ACCUSOLVER_CHECK(feed_head_[feed.clause] == k);
        feed_head_[feed.clause] = feed.next;
    }
    feeds_.resize(con.first_feed);
    constraints_.pop_back();
}

void State::backtrack(int level) {
    ACCUSOLVER_CHECK(level >= 0 && level <= decision_level());
    // Remove the constraints of the closed levels first, so that undoing the
    // assignments does not update them.
    while (!constraints_.empty() && constraints_.back().level > level) remove_last_constraint();
    if (level == decision_level()) return;
    const std::uint32_t target = trail_lim_[static_cast<std::size_t>(level)];
    while (trail_.size() > target) {
        unassign(trail_.back());
        trail_.pop_back();
    }
    trail_lim_.resize(static_cast<std::size_t>(level));
    // The queued work belonged to the undone assignments; the state at this
    // level was propagated before the search went deeper.
    for (ConstraintId k : queue_) {
        if (k < constraints_.size()) constraints_[k].queued = false;
    }
    queue_.clear();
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

    // The constraints and the running sum, recomputed from the clause counters.
    std::uint32_t violated = 0;
    Weight sum_slack = 0;
    std::vector<Weight> term_weight(term_weight_.size(), 0);
    for (std::size_t i = 0; i < constraints_.size(); ++i) {
        const Constraint& con = constraints_[i];
        const std::size_t end = i + 1 < constraints_.size() ? constraints_[i + 1].first_feed : feeds_.size();
        Weight slack = con.rhs;
        Weight open_weight = 0;
        for (std::size_t k = con.first_feed; k < end; ++k) {
            const Feed& feed = feeds_[k];
            if (feed.constraint != i) ok = false;
            const ClauseId c = feed.clause;
            switch (term_state(feed.kind, num_true_[c], num_false_[c], size_[c])) {
                case TermState::True: slack -= feed.weight; break;
                case TermState::Open: open_weight += feed.weight; break;
                case TermState::False: break;
            }
        }
        if (slack != con.slack || open_weight != con.open) ok = false;
        const bool summed = sum_check_ && slack < open_weight;
        if (summed) sum_slack += slack;
        for (std::size_t k = con.first_feed; k < end; ++k) {
            const Feed& feed = feeds_[k];
            const ClauseId c = feed.clause;
            const bool in_sum = summed && feed.lit != kNoLit &&
                                term_state(feed.kind, num_true_[c], num_false_[c], size_[c]) == TermState::Open;
            if (in_sum) term_weight[feed.lit] += feed.weight;
            if (in_sum != feed.in_sum) ok = false;
        }
        if (con.level > decision_level() || (i > 0 && constraints_[i - 1].level > con.level)) ok = false;
        if (con.queued != (std::find(queue_.begin(), queue_.end(), i) != queue_.end())) ok = false;
        if (con.slack < 0) ++violated;
    }
    if (violated != num_violated_) ok = false;
    Weight sum_cancelled = 0;
    for (std::size_t y = 0; 2 * y < term_weight.size(); ++y) {
        sum_cancelled += std::min(term_weight[2 * y], term_weight[2 * y + 1]);
    }
    if (sum_slack != sum_slack_ || term_weight != term_weight_ || sum_cancelled != sum_cancelled_) ok = false;
    // Every feed is on its clause's list, newest first.
    std::size_t listed = 0;
    for (ClauseId c = 0; c < num_clauses(); ++c) {
        for (std::uint32_t k = feed_head_[c]; k != kNoFeed; k = feeds_[k].next) {
            if (k >= feeds_.size() || feeds_[k].clause != c) return false;
            if (feeds_[k].next != kNoFeed && feeds_[k].next >= k) return false;
            ++listed;
        }
    }
    if (listed != feeds_.size()) ok = false;
    return ok;
}

}  // namespace accusolver
