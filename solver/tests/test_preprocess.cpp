#include <algorithm>
#include <cstdint>
#include <random>
#include <vector>

#include "preprocess.hpp"
#include "reader.hpp"
#include "testing.hpp"

using namespace accusolver;

namespace {

Instance parse_wcnf(const char* text) { return read_instance(text, InputFormat::Auto).instance; }

// Every assignment has the same evaluation in both instances.
bool same_scores(const Instance& a, const Instance& b) {
    if (a.num_vars != b.num_vars) return false;
    Assignment x(a.num_vars);
    for (std::uint64_t mask = 0; mask < (std::uint64_t{1} << a.num_vars); ++mask) {
        for (Var v = 0; v < a.num_vars; ++v) x[v] = (mask >> v) & 1;
        const Evaluation ea = evaluate(a, x);
        const Evaluation eb = evaluate(b, x);
        if (ea.hard_satisfied != eb.hard_satisfied || ea.score != eb.score || ea.cost != eb.cost) {
            return false;
        }
    }
    return true;
}

}  // namespace

TEST(preprocess_cancels_opposite_units) {
    const Instance in = parse_wcnf("3 1 0\n5 -1 0\n");
    const Instance out = preprocess(in);
    CHECK(out.satisfied_constant == 3 && out.falsified_constant == 3);
    CHECK(out.num_clauses() == 1 && out.weight[0] == 2);
    CHECK(same_scores(in, out));
}

TEST(preprocess_resolves_binary_pairs) {
    const Instance in = parse_wcnf("2 1 2 0\n3 1 -2 0\n");
    PreprocessStats stats;
    const Instance out = preprocess(in, &stats);
    CHECK(stats.resolved == 1);
    CHECK(out.satisfied_constant == 2);
    CHECK(out.num_clauses() == 2);  // (1) of weight 2 and (1 | -2) of weight 1
    CHECK(same_scores(in, out));
}

TEST(preprocess_chains_rules) {
    // (1|2),(1|-2) give (1) and a constant; then (1),(-1) cancel.
    const Instance in = parse_wcnf("1 1 2 0\n1 1 -2 0\n1 -1 0\n");
    const Instance out = preprocess(in);
    CHECK(out.num_clauses() == 0);
    CHECK(out.satisfied_constant == 2 && out.falsified_constant == 1);
    CHECK(same_scores(in, out));
}

TEST(preprocess_handles_longer_clauses_and_duplicates) {
    const Instance in = parse_wcnf("1 1 2 3 0\n1 1 2 -3 0\n2 4 5 0\n3 5 4 0\n");
    PreprocessStats stats;
    const Instance out = preprocess(in, &stats);
    CHECK(stats.merged == 1 && stats.resolved == 1);
    CHECK(out.num_clauses() == 2);  // (1|2) and (4|5) of weight 5
    CHECK(same_scores(in, out));
}

TEST(preprocess_keeps_hard_clauses) {
    const Instance in = parse_wcnf("h 1 2 0\nh 1 -2 0\n1 -1 0\n");
    const Instance out = preprocess(in);
    CHECK(out.num_hard() == 2);
    CHECK(same_scores(in, out));
}

TEST(preprocess_preserves_scores_on_random_instances) {
    std::mt19937_64 rng(99);
    for (int round = 0; round < 300; ++round) {
        Instance in;
        const std::uint32_t n = 1 + static_cast<std::uint32_t>(rng() % 7);
        const int m = static_cast<int>(rng() % (6 * n + 1));
        std::vector<Lit> lits;
        for (int i = 0; i < m; ++i) {
            lits.clear();
            const int k = static_cast<int>(rng() % 4);
            for (int j = 0; j < k; ++j) lits.push_back(make_lit(static_cast<Var>(rng() % n), (rng() & 1) != 0));
            in.add_clause(lits, 1 + static_cast<Weight>(rng() % 9), rng() % 6 == 0);
        }
        in.num_vars = n;
        const Instance out = preprocess(in);
        CHECK(same_scores(in, out));

        // The result does not depend on the clause order.
        Instance shuffled;
        std::vector<std::size_t> order(in.num_clauses());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::shuffle(order.begin(), order.end(), rng);
        for (std::size_t i : order) {
            const auto c = in.clause(i);
            lits.assign(c.begin(), c.end());
            shuffled.add_clause(lits, in.hard[i] ? 0 : in.weight[i], in.hard[i] != 0);
        }
        shuffled.num_vars = n;
        shuffled.satisfied_constant = in.satisfied_constant;
        shuffled.falsified_constant = in.falsified_constant;
        shuffled.hard_conflict = in.hard_conflict;
        const Instance out2 = preprocess(shuffled);
        std::vector<std::pair<std::vector<Lit>, Weight>> soft1, soft2;
        for (std::size_t c = 0; c < out.num_clauses(); ++c) {
            if (!out.hard[c]) soft1.push_back({{out.clause(c).begin(), out.clause(c).end()}, out.weight[c]});
        }
        for (std::size_t c = 0; c < out2.num_clauses(); ++c) {
            if (!out2.hard[c]) soft2.push_back({{out2.clause(c).begin(), out2.clause(c).end()}, out2.weight[c]});
        }
        CHECK(soft1 == soft2);
        CHECK(out.satisfied_constant == out2.satisfied_constant);
    }
}
