#include "local_search.hpp"

#include <algorithm>
#include <random>

#include "check.hpp"

namespace accusolver {

OneFlip::OneFlip(const Instance& instance)
    : inst_(instance),
      values_(instance.num_vars, 0),
      num_true_(instance.num_clauses(), 0),
      true_sum_(instance.num_clauses(), 0),
      gain_(instance.num_vars),
      improving_pos_(instance.num_vars, -1) {
    occ_start_.assign(static_cast<std::size_t>(inst_.num_vars) + 1, 0);
    for (Lit l : inst_.lits) ++occ_start_[var_of(l) + 1];
    for (std::size_t v = 1; v < occ_start_.size(); ++v) occ_start_[v] += occ_start_[v - 1];
    occ_.resize(inst_.lits.size());
    std::vector<std::uint32_t> fill(occ_start_.begin(), occ_start_.end() - 1);
    for (std::uint32_t c = 0; c < inst_.num_clauses(); ++c) {
        for (Lit l : inst_.clause(c)) occ_[fill[var_of(l)]++] = {c, l};
    }
}

void OneFlip::add_gain(Var v, std::int64_t hard, Weight soft) {
    Gain& g = gain_[v];
    g.hard += hard;
    g.soft += soft;
    const bool in = improving_pos_[v] >= 0;
    if (g.positive() && !in) {
        improving_pos_[v] = static_cast<std::int64_t>(improving_.size());
        improving_.push_back(v);
    } else if (!g.positive() && in) {
        const Var last = improving_.back();
        improving_[static_cast<std::size_t>(improving_pos_[v])] = last;
        improving_pos_[last] = improving_pos_[v];
        improving_.pop_back();
        improving_pos_[v] = -1;
    }
}

void OneFlip::reset(const Assignment& assignment) {
    ACCUSOLVER_CHECK(assignment.size() >= inst_.num_vars);
    for (Var v = 0; v < inst_.num_vars; ++v) values_[v] = assignment[v];
    for (Var v : improving_) improving_pos_[v] = -1;
    improving_.clear();
    std::fill(gain_.begin(), gain_.end(), Gain{});
    for (std::uint32_t c = 0; c < inst_.num_clauses(); ++c) {
        num_true_[c] = 0;
        true_sum_[c] = 0;
        for (Lit l : inst_.clause(c)) {
            if (lit_true(l)) {
                ++num_true_[c];
                true_sum_[c] += var_of(l);
            }
        }
        const std::int64_t h = inst_.hard[c] ? 1 : 0;
        const Weight s = inst_.weight[c];
        if (num_true_[c] == 0) {
            for (Lit l : inst_.clause(c)) add_gain(var_of(l), h, s);  // a flip makes it true
        } else if (num_true_[c] == 1) {
            add_gain(static_cast<Var>(true_sum_[c]), -h, -s);  // a flip breaks it
        }
    }
}

void OneFlip::flip(Var v) {
    values_[v] ^= 1;
    for (std::uint32_t k = occ_start_[v]; k < occ_start_[v + 1]; ++k) {
        const std::uint32_t c = occ_[k].clause;
        const std::int64_t h = inst_.hard[c] ? 1 : 0;
        const Weight s = inst_.weight[c];
        if (lit_true(occ_[k].lit)) {
            // The literal of v in c became true.
            if (num_true_[c] == 0) {
                // c becomes satisfied with v as its only true literal: no
                // other flip makes it true, and flipping v breaks it.
                for (Lit l : inst_.clause(c)) {
                    if (var_of(l) != v) add_gain(var_of(l), -h, -s);
                }
                add_gain(v, -2 * h, -2 * s);
            } else if (num_true_[c] == 1) {
                add_gain(static_cast<Var>(true_sum_[c]), h, s);  // no longer the only one
            }
            ++num_true_[c];
            true_sum_[c] += v;
        } else {
            // The literal of v in c became false.
            if (num_true_[c] == 1) {
                // c becomes falsified: every flip of its variables makes it true.
                for (Lit l : inst_.clause(c)) {
                    if (var_of(l) != v) add_gain(var_of(l), h, s);
                }
                add_gain(v, 2 * h, 2 * s);
            } else if (num_true_[c] == 2) {
                add_gain(static_cast<Var>(true_sum_[c] - v), -h, -s);  // now the only one
            }
            --num_true_[c];
            true_sum_[c] -= v;
        }
    }
}

std::uint64_t OneFlip::climb(std::uint64_t max_flips) {
    std::uint64_t flips = 0;
    while (!improving_.empty() && flips < max_flips) {
        Var best = improving_[0];
        for (Var v : improving_) {
            if (gain_[v] > gain_[best] || (gain_[v] == gain_[best] && v < best)) best = v;
        }
        flip(best);
        ++flips;
    }
    return flips;
}

bool OneFlip::consistent() const {
    std::vector<Gain> gain(inst_.num_vars);
    for (std::uint32_t c = 0; c < inst_.num_clauses(); ++c) {
        std::uint32_t t = 0;
        std::uint64_t sum = 0;
        for (Lit l : inst_.clause(c)) {
            if (lit_true(l)) {
                ++t;
                sum += var_of(l);
            }
        }
        if (t != num_true_[c] || sum != true_sum_[c]) return false;
        const std::int64_t h = inst_.hard[c] ? 1 : 0;
        const Weight s = inst_.weight[c];
        if (t == 0) {
            for (Lit l : inst_.clause(c)) {
                gain[var_of(l)].hard += h;
                gain[var_of(l)].soft += s;
            }
        } else if (t == 1) {
            gain[sum].hard -= h;
            gain[sum].soft -= s;
        }
    }
    for (Var v = 0; v < inst_.num_vars; ++v) {
        if (!(gain[v] == gain_[v])) return false;
        if (gain[v].positive() != (improving_pos_[v] >= 0)) return false;
        if (improving_pos_[v] >= 0 && improving_[static_cast<std::size_t>(improving_pos_[v])] != v) return false;
    }
    return true;
}

LocalSearchResult local_search(const Instance& instance, int restarts, std::uint64_t seed) {
    LocalSearchResult result;
    OneFlip ls(instance);
    std::mt19937_64 rng(seed);
    Assignment start(instance.num_vars);
    const std::uint64_t max_flips = 100 * static_cast<std::uint64_t>(instance.num_vars) + 1000;
    for (int r = 0; r < restarts; ++r) {
        for (auto& value : start) value = static_cast<std::uint8_t>(rng() & 1);
        ls.reset(start);
        result.flips += ls.climb(max_flips);
        const Evaluation e = evaluate(instance, ls.assignment());
        if (e.hard_satisfied && (!result.found || e.score > result.score)) {
            result.found = true;
            result.score = e.score;
            result.assignment = ls.assignment();
        }
    }
    return result;
}

}  // namespace accusolver
