#include <algorithm>
#include <cstdint>
#include <random>
#include <vector>

#include "reader.hpp"
#include "state.hpp"
#include "testing.hpp"

using namespace accusolver;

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

namespace {

// The literals that the queued constraints imply, sorted.
std::vector<Lit> implied(State& s) {
    std::vector<Lit> out;
    s.implied_literals(out);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

}  // namespace

TEST(propagation_excludes_literals_beyond_the_slack) {
    // With x1 true, the TwoTrue terms of (x1 | x2), (x1 | x3), (x1 | x4) are
    // the literals x2, x3, x4. With x5 true, the Falsified term of (-x5 | x6)
    // is the literal -x6.
    const Instance inst = read_instance("1 1 2 0\n1 1 3 0\n2 1 4 0\n1 -5 6 0\n", InputFormat::Auto).instance;
    State s(inst);
    s.enable_propagation();
    s.assign(from_dimacs(1));
    s.assign(from_dimacs(5));
    // x2 + x3 + 2 x4 + -x6 <= 1: x4 alone would exceed the slack.
    const std::vector<Term> terms{{0, TermKind::TwoTrue, 1}, {1, TermKind::TwoTrue, 1},
                                  {2, TermKind::TwoTrue, 2}, {3, TermKind::Falsified, 1}};
    s.add_constraint(1, terms);
    CHECK((implied(s) == std::vector<Lit>{from_dimacs(-4)}));
    s.assign(from_dimacs(-4));
    CHECK(implied(s).empty());  // nothing was queued again
    s.new_decision_level();
    s.assign(from_dimacs(2));  // slack 0: every open term must stay false
    CHECK((implied(s) == std::vector<Lit>{from_dimacs(-3), from_dimacs(6)}));
    CHECK(s.consistent());
}

TEST(propagation_waits_for_the_last_literal_of_a_falsified_term) {
    // With x1 true, the Falsified term of (-x1 | x2 | x3) with weight 2 is
    // [x2 and x3 false]. At slack 1 it must stay false, which forces the last
    // of x2, x3 once the other is false.
    const Instance inst = read_instance("2 -1 2 3 0\n", InputFormat::Auto).instance;
    State s(inst);
    s.enable_propagation();
    s.assign(from_dimacs(1));
    s.add_constraint(1, std::vector<Term>{{0, TermKind::Falsified, 2}});
    CHECK(implied(s).empty());
    s.new_decision_level();
    s.assign(from_dimacs(-2));
    CHECK((implied(s) == std::vector<Lit>{from_dimacs(3)}));
    s.backtrack(0);
    s.new_decision_level();
    s.assign(from_dimacs(-3));
    CHECK((implied(s) == std::vector<Lit>{from_dimacs(2)}));
    CHECK(s.consistent());
}

TEST(propagation_conflict_shows_as_a_violated_constraint) {
    // x2 <= 0 and -x2 <= 0, from the TwoTrue terms of (x1 | x2) and (x1 | -x2).
    const Instance inst = read_instance("1 1 2 0\n1 1 -2 0\n", InputFormat::Auto).instance;
    State s(inst);
    s.enable_propagation();
    s.assign(from_dimacs(1));
    s.add_constraint(0, std::vector<Term>{{0, TermKind::TwoTrue, 1}});
    s.add_constraint(0, std::vector<Term>{{1, TermKind::TwoTrue, 1}});
    CHECK((implied(s) == std::vector<Lit>{from_dimacs(2), from_dimacs(-2)}));
    s.assign(from_dimacs(-2));
    CHECK(s.num_violated() == 1);
}

TEST(constraints_stay_consistent_under_random_operations) {
    std::mt19937_64 rng(2718);
    for (int round = 0; round < 300; ++round) {
        const Instance inst = random_instance(rng);
        State s(inst);
        const bool sum = round % 2 == 1;  // with the running sum check
        if (sum) s.enable_sum_check();
        const bool propagate = round % 4 >= 2;  // with constraint propagation
        if (propagate) s.enable_propagation();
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
            } else if (propagate && op == 8) {
                // Every implied literal -x is implied: setting x violates a constraint.
                std::vector<Lit> out;
                s.implied_literals(out);
                for (Lit l : out) {
                    if (s.lit_value(l) != Value::Unassigned) continue;
                    s.new_decision_level();
                    s.assign(negate(l));
                    CHECK(s.num_violated() > 0);
                    s.backtrack(s.decision_level() - 1);
                }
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
