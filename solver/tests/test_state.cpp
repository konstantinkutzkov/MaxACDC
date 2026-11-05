#include <cstdint>
#include <random>
#include <vector>

#include "reader.hpp"
#include "state.hpp"
#include "testing.hpp"

using namespace accusolver;

namespace {

Instance parse_wcnf(const char* text) { return read_instance(text, InputFormat::Auto).instance; }

// A random instance with clauses of length 0-4, weights and hard clauses.
// add_clause normalizes, so some clauses become constants.
Instance random_instance(std::mt19937_64& rng) {
    Instance inst;
    const std::uint32_t n = 1 + static_cast<std::uint32_t>(rng() % 12);
    const int m = static_cast<int>(rng() % (4 * n + 1));
    std::vector<Lit> lits;
    for (int i = 0; i < m; ++i) {
        lits.clear();
        const int k = static_cast<int>(rng() % 5);
        for (int j = 0; j < k; ++j) {
            lits.push_back(make_lit(static_cast<Var>(rng() % n), (rng() & 1) != 0));
        }
        const bool hard = rng() % 4 == 0;
        inst.add_clause(lits, 1 + static_cast<Weight>(rng() % 1000), hard);
    }
    inst.num_vars = n;
    return inst;
}

// Checks that the counters, weights and trail are those of a fresh state.
bool same_as_fresh(const State& s) {
    const State fresh(s.instance());
    if (s.decision_level() != 0 || !s.trail().empty()) return false;
    if (s.satisfied_weight() != fresh.satisfied_weight() ||
        s.falsified_weight() != fresh.falsified_weight() ||
        s.open_weight() != fresh.open_weight() ||
        s.num_falsified_hard() != fresh.num_falsified_hard()) {
        return false;
    }
    for (ClauseId c = 0; c < s.num_clauses(); ++c) {
        if (s.num_true(c) != 0 || s.num_false(c) != 0) return false;
    }
    for (Var v = 0; v < s.num_vars(); ++v) {
        if (s.value(v) != Value::Unassigned) return false;
    }
    return true;
}

}  // namespace

TEST(state_starts_open) {
    const Instance inst = parse_wcnf("h 1 2 0\n3 -1 0\n2 -2 3 0\n1 -3 4 0\n");
    const State s(inst);
    CHECK(s.satisfied_weight() == 0);
    CHECK(s.falsified_weight() == 0);
    CHECK(s.open_weight() == 6);
    CHECK(!s.hard_violated());
    CHECK(s.occurrences(from_dimacs(-2)).size() == 1);
    CHECK(s.occurrences(from_dimacs(1)).size() == 1);
    CHECK(s.consistent());
}

TEST(state_tracks_hand_computed_assignments) {
    // Clauses: 0 = h (1 | 2), 1 = 3 (-1), 2 = 2 (-2 | 3), 3 = 1 (-3 | 4).
    const Instance inst = parse_wcnf("h 1 2 0\n3 -1 0\n2 -2 3 0\n1 -3 4 0\n");
    State s(inst);
    s.new_decision_level();
    s.assign(from_dimacs(-2));
    CHECK(s.num_false(0) == 1 && !s.is_falsified(0));
    CHECK(s.is_satisfied(2));
    CHECK(s.satisfied_weight() == 2 && s.open_weight() == 4);
    CHECK(s.lit_value(from_dimacs(2)) == Value::False);
    CHECK(s.lit_value(from_dimacs(-2)) == Value::True);
    CHECK(s.lit_value(from_dimacs(3)) == Value::Unassigned);

    s.new_decision_level();
    s.assign(from_dimacs(-1));
    CHECK(s.is_falsified(0));
    CHECK(s.hard_violated() && s.num_falsified_hard() == 1);
    CHECK(s.satisfied_weight() == 5 && s.open_weight() == 1);
    CHECK(s.level(1) == 1 && s.level(0) == 2);

    s.assign(from_dimacs(3));
    s.assign(from_dimacs(-4));
    CHECK(s.is_falsified(3));
    CHECK(s.satisfied_weight() == 5 && s.falsified_weight() == 1 && s.open_weight() == 0);
    CHECK(s.consistent());

    s.backtrack(1);
    CHECK(s.decision_level() == 1);
    CHECK(s.trail().size() == 1);
    CHECK(!s.hard_violated());
    CHECK(s.satisfied_weight() == 2 && s.falsified_weight() == 0 && s.open_weight() == 4);
    CHECK(s.consistent());

    s.backtrack(0);
    CHECK(same_as_fresh(s));
}

TEST(state_includes_constants) {
    // A soft tautology (weight 2) and an empty soft clause (weight 4).
    const Instance inst = parse_wcnf("2 1 -1 0\n4 0\n1 1 0\n");
    State s(inst);
    CHECK(s.satisfied_weight() == 2 && s.falsified_weight() == 4 && s.open_weight() == 1);
    s.new_decision_level();
    s.assign(from_dimacs(-1));
    CHECK(s.falsified_weight() == 5 && s.open_weight() == 0);
}

TEST(state_hard_conflict_from_instance) {
    const Instance inst = parse_wcnf("h 0\n1 1 0\n");
    const State s(inst);
    CHECK(s.hard_violated());
    CHECK(s.num_falsified_hard() == 0);
}

TEST(state_random_assign_and_undo) {
    std::mt19937_64 rng(12345);
    for (int round = 0; round < 300; ++round) {
        const Instance inst = random_instance(rng);
        State s(inst);
        for (int step = 0; step < 60; ++step) {
            std::vector<Var> free;
            for (Var v = 0; v < s.num_vars(); ++v) {
                if (s.value(v) == Value::Unassigned) free.push_back(v);
            }
            if (!free.empty() && rng() % 10 < 6) {
                s.new_decision_level();
                const int k = 1 + static_cast<int>(rng() % 3);
                for (int j = 0; j < k && !free.empty(); ++j) {
                    const std::size_t i = rng() % free.size();
                    s.assign(make_lit(free[i], (rng() & 1) != 0));
                    free[i] = free.back();
                    free.pop_back();
                }
            } else {
                s.backtrack(static_cast<int>(rng() % static_cast<std::uint64_t>(s.decision_level() + 1)));
            }
            CHECK(s.consistent());
            CHECK(s.satisfied_weight() + s.falsified_weight() + s.open_weight() ==
                  inst.total_soft_weight());
            if (s.trail().size() == s.num_vars()) {
                // A complete assignment: the state agrees with evaluate().
                Assignment a(s.num_vars());
                for (Var v = 0; v < s.num_vars(); ++v) a[v] = s.value(v) == Value::True ? 1 : 0;
                const Evaluation e = evaluate(inst, a);
                CHECK(s.open_weight() == 0);
                CHECK(s.satisfied_weight() == e.score && s.falsified_weight() == e.cost);
                CHECK(s.hard_violated() == !e.hard_satisfied);
            }
        }
        s.backtrack(0);
        CHECK(same_as_fresh(s));
        CHECK(s.consistent());
    }
}
