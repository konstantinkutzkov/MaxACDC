#include <cstdint>
#include <random>
#include <vector>

#include "reader.hpp"
#include "state.hpp"
#include "testing.hpp"

using namespace msolver;

namespace {

Instance random_instance(std::mt19937_64& rng) {
    Instance inst;
    const std::uint32_t n = 2 + static_cast<std::uint32_t>(rng() % 10);
    const int m = 1 + static_cast<int>(rng() % (4 * n));
    std::vector<Lit> lits;
    for (int i = 0; i < m; ++i) {
        lits.clear();
        const int k = 1 + static_cast<int>(rng() % 4);
        for (int j = 0; j < k; ++j) lits.push_back(make_lit(static_cast<Var>(rng() % n), (rng() & 1) != 0));
        inst.add_clause(lits, 1 + static_cast<Weight>(rng() % 9), rng() % 5 == 0);
    }
    inst.num_vars = n;
    return inst;
}

}  // namespace

TEST(constraint_follows_lemma_2_4_by_hand) {
    // Clauses 0, 1: (v | u1), (v | u2). Clauses 2, 3: (-v | w1), (-v | w2).
    // With v = x1, u1 = x2, u2 = x3, w1 = x4, w2 = x5.
    const Instance inst = read_instance("1 1 2 0\n1 1 3 0\n1 -1 4 0\n1 -1 5 0\n", InputFormat::Auto).instance;
    State s(inst);
    s.new_decision_level();
    s.assign(from_dimacs(-1));  // the branch v = 0
    // C(v): -u1 - u2 + w1 + w2 <= 1, written with clause terms.
    const std::vector<Term> terms{{0, TermKind::Falsified, 1}, {1, TermKind::Falsified, 1},
                                  {2, TermKind::TwoTrue, 1}, {3, TermKind::TwoTrue, 1}};
    const ConstraintId k = s.add_constraint(1, terms);
    CHECK(s.slack(k) == 1 && s.open_term_weight(k) == 4 && s.num_violated() == 0);

    s.new_decision_level();
    s.assign(from_dimacs(-2));  // u1 = 0: the term -u1 is true
    CHECK(s.slack(k) == 0 && s.open_term_weight(k) == 3);
    s.assign(from_dimacs(3));  // u2 = 1: the term -u2 is false
    CHECK(s.slack(k) == 0 && s.open_term_weight(k) == 2);
    s.assign(from_dimacs(4));  // w1 = 1: the term w1 is true, slack -1
    CHECK(s.slack(k) == -1 && s.open_term_weight(k) == 1 && s.num_violated() == 1);
    s.assign(from_dimacs(-5));  // w2 = 0: the term w2 is false
    CHECK(s.slack(k) == -1 && s.open_term_weight(k) == 0);
    CHECK(s.consistent());

    s.backtrack(1);  // the constraint stays, its counters come back
    CHECK(s.num_constraints() == 1 && s.slack(k) == 1 && s.open_term_weight(k) == 4);
    CHECK(s.num_violated() == 0);
    s.backtrack(0);  // leaving the branch removes it
    CHECK(s.num_constraints() == 0 && s.consistent());
}

TEST(constraint_weights_and_initial_state) {
    // Terms that are already decided count from the start.
    const Instance inst = read_instance("3 1 2 0\n2 -1 3 0\n", InputFormat::Auto).instance;
    State s(inst);
    s.new_decision_level();
    s.assign(from_dimacs(-1));
    s.assign(from_dimacs(-2));  // clause 0 is falsified: its Falsified term is true
    s.assign(from_dimacs(3));   // clause 1 has two true literals: its TwoTrue term is true
    const std::vector<Term> terms{{0, TermKind::Falsified, 3}, {1, TermKind::TwoTrue, 2}};
    const ConstraintId k = s.add_constraint(4, terms);
    CHECK(s.slack(k) == -1 && s.open_term_weight(k) == 0 && s.num_violated() == 1);
    CHECK(s.consistent());
}

TEST(sum_check_refutes_complementary_constraints) {
    // With x1 true, the clause (x1 | l) has two true literals exactly when l
    // is true, so its TwoTrue term equals the literal l.
    const Instance inst =
        read_instance("1 1 2 0\n1 1 3 0\n1 1 4 0\n1 1 -2 0\n1 1 -3 0\n1 1 -4 0\n", InputFormat::Auto).instance;
    State s(inst);
    s.enable_sum_check();
    s.assign(from_dimacs(1));
    // x2 + x3 + x4 <= 1 and -x2 + -x3 + -x4 <= 1 at the root. Neither is
    // violated, but their sum cancels to 3 <= 2.
    std::vector<Term> positive;
    std::vector<Term> negative;
    for (int i = 0; i < 3; ++i) {
        positive.push_back({static_cast<ClauseId>(i), TermKind::TwoTrue, 1, from_dimacs(2 + i)});
        negative.push_back({static_cast<ClauseId>(3 + i), TermKind::TwoTrue, 1, from_dimacs(-2 - i)});
    }
    s.add_constraint(1, positive);
    s.add_constraint(1, negative);
    CHECK(s.num_violated() == 0);
    CHECK(s.sum_slack() == 2 && s.sum_cancelled() == 3 && s.sum_violated());
    // A constraint whose slack covers its open weight stays out of the sum.
    s.add_constraint(5, std::vector<Term>{{0, TermKind::TwoTrue, 2, from_dimacs(2)}});
    CHECK(s.sum_slack() == 2 && s.sum_cancelled() == 3 && s.consistent());

    s.new_decision_level();
    s.assign(from_dimacs(2));  // slacks 0 and 1; x3 and x4 still cancel
    CHECK(s.sum_slack() == 1 && s.sum_cancelled() == 2 && s.sum_violated());
    s.assign(from_dimacs(3));  // the first constraint is violated, the second leaves the sum
    CHECK(s.num_violated() == 1);
    CHECK(s.sum_slack() == -1 && s.sum_cancelled() == 0 && s.consistent());
    s.backtrack(0);
    CHECK(s.sum_slack() == 2 && s.sum_cancelled() == 3 && s.consistent());
}

TEST(constraints_stay_consistent_under_random_operations) {
    std::mt19937_64 rng(2718);
    for (int round = 0; round < 300; ++round) {
        const Instance inst = random_instance(rng);
        State s(inst);
        const bool sum = round % 2 == 1;  // with the running sum check
        if (sum) s.enable_sum_check();
        for (int step = 0; step < 80; ++step) {
            std::vector<Var> free;
            for (Var v = 0; v < s.num_vars(); ++v) {
                if (s.value(v) == Value::Unassigned) free.push_back(v);
            }
            const std::uint64_t op = rng() % 10;
            if (op < 5 && !free.empty()) {
                s.new_decision_level();
                const int k = 1 + static_cast<int>(rng() % 2);
                for (int j = 0; j < k && !free.empty(); ++j) {
                    const std::size_t i = rng() % free.size();
                    s.assign(make_lit(free[i], (rng() & 1) != 0));
                    free[i] = free.back();
                    free.pop_back();
                }
            } else if (op < 8 && s.decision_level() > 0) {
                // A constraint over random clauses, some of them repeated.
                std::vector<Term> terms;
                const int t = static_cast<int>(rng() % 6);
                for (int j = 0; j < t && s.num_clauses() > 0; ++j) {
                    // Any literal keeps the bookkeeping of the sum exact.
                    const Lit lit = rng() % 2 == 0 ? kNoLit : static_cast<Lit>(rng() % (2 * s.num_vars()));
                    terms.push_back({static_cast<ClauseId>(rng() % s.num_clauses()),
                                     rng() % 2 == 0 ? TermKind::Falsified : TermKind::TwoTrue,
                                     1 + static_cast<Weight>(rng() % 5), lit});
                }
                s.add_constraint(static_cast<Weight>(rng() % 12) - 2, terms);
            } else {
                s.backtrack(static_cast<int>(rng() % static_cast<std::uint64_t>(s.decision_level() + 1)));
            }
            CHECK(s.consistent());
        }
        s.backtrack(0);
        CHECK(s.num_constraints() == 0);
        CHECK(s.num_violated() == 0);
        CHECK(s.sum_slack() == 0 && s.sum_cancelled() == 0);
        CHECK(s.consistent());
    }
}
