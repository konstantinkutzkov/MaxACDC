#include "preprocess.hpp"

#include <algorithm>
#include <deque>
#include <map>
#include <vector>

namespace accusolver {

Instance preprocess(const Instance& instance, PreprocessStats* stats) {
    PreprocessStats local;
    PreprocessStats& st = stats != nullptr ? *stats : local;

    // The soft clauses, keyed by their sorted literals. Ordered, so that the
    // result is deterministic.
    std::map<std::vector<Lit>, Weight> soft;
    for (std::size_t c = 0; c < instance.num_clauses(); ++c) {
        if (instance.hard[c]) continue;
        const auto lits = instance.clause(c);
        auto [it, inserted] = soft.try_emplace(std::vector<Lit>(lits.begin(), lits.end()), 0);
        if (!inserted) ++st.merged;
        it->second += instance.weight[c];
    }

    Instance out;
    out.num_vars = instance.num_vars;
    out.hard_conflict = instance.hard_conflict;
    out.from_maxcut = instance.from_maxcut;
    out.cut_offset = instance.cut_offset;
    out.satisfied_constant = instance.satisfied_constant;
    out.falsified_constant = instance.falsified_constant;

    std::deque<std::vector<Lit>> work;
    for (const auto& [lits, w] : soft) work.push_back(lits);
    std::vector<Lit> partner;
    while (!work.empty()) {
        const std::vector<Lit> clause = std::move(work.front());
        work.pop_front();
        for (std::size_t i = 0; i < clause.size(); ++i) {
            const auto self = soft.find(clause);
            if (self == soft.end()) break;  // used up
            // The partner differs from the clause exactly at position i.
            partner = clause;
            partner[i] = negate(partner[i]);
            std::sort(partner.begin(), partner.end());
            const auto other = soft.find(partner);
            if (other == soft.end()) continue;
            const Weight m = std::min(self->second, other->second);
            std::vector<Lit> rest = clause;
            rest.erase(rest.begin() + static_cast<std::ptrdiff_t>(i));
            self->second -= m;
            other->second -= m;
            if (other->second == 0) soft.erase(other);
            const bool self_empty = self->second == 0;
            if (self_empty) soft.erase(self);
            out.satisfied_constant += m;
            if (rest.empty()) {
                out.falsified_constant += m;
            } else {
                soft[rest] += m;
                work.push_back(rest);
            }
            ++st.resolved;
            if (self_empty) break;
        }
    }

    // The hard clauses as in the input, then the soft clauses.
    std::vector<Lit> lits;
    for (std::size_t c = 0; c < instance.num_clauses(); ++c) {
        if (!instance.hard[c]) continue;
        const auto clause = instance.clause(c);
        lits.assign(clause.begin(), clause.end());
        out.add_clause(lits, 0, true);
    }
    for (const auto& [clause, w] : soft) {
        lits = clause;
        out.add_clause(lits, w, false);
    }
    out.num_vars = instance.num_vars;
    return out;
}

}  // namespace accusolver
