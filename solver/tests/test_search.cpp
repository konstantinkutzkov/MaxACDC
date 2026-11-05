#include <cstdint>
#include <random>
#include <vector>

#include "reader.hpp"
#include "search.hpp"
#include "testing.hpp"

using namespace accusolver;

namespace {

Instance parse_wcnf(const char* text, InputFormat format = InputFormat::Auto) {
    return read_instance(text, format).instance;
}

// The optimum by evaluating every assignment: -1 if no assignment satisfies
// the hard clauses.
Weight enumerate_optimum(const Instance& inst) {
    Weight best = -1;
    Assignment a(inst.num_vars);
    for (std::uint64_t mask = 0; mask < (std::uint64_t{1} << inst.num_vars); ++mask) {
        for (Var v = 0; v < inst.num_vars; ++v) a[v] = (mask >> v) & 1;
        const Evaluation e = evaluate(inst, a);
        if (e.hard_satisfied && e.score > best) best = e.score;
    }
    return best;
}

Instance random_instance(std::mt19937_64& rng) {
    Instance inst;
    const std::uint32_t n = static_cast<std::uint32_t>(rng() % 11);
    const int m = n == 0 ? 0 : static_cast<int>(rng() % (5 * n + 1));
    const Weight max_weight = (rng() % 2 == 0) ? 1 : 1000;
    std::vector<Lit> lits;
    for (int i = 0; i < m; ++i) {
        lits.clear();
        const int k = static_cast<int>(rng() % 5);
        for (int j = 0; j < k; ++j) {
            lits.push_back(make_lit(static_cast<Var>(rng() % n), (rng() & 1) != 0));
        }
        inst.add_clause(lits, 1 + static_cast<Weight>(rng() % static_cast<std::uint64_t>(max_weight)),
                        rng() % 5 == 0);
    }
    inst.num_vars = n;
    return inst;
}

}  // namespace

TEST(search_solves_example) {
    const Instance inst = parse_wcnf("h 1 2 0\n3 -1 0\n2 -2 3 0\n1 -3 4 0\n");
    const SearchResult r = Search(inst).run();
    CHECK(r.status == Status::Optimum);
    CHECK(r.score == 6);
    CHECK((r.assignment == Assignment{0, 1, 1, 1}));
    CHECK(r.stats.nodes >= 1);
}

TEST(search_detects_unsatisfiable_hard_clauses) {
    CHECK(Search(parse_wcnf("h 1 0\nh -1 0\n1 2 0\n")).run().status == Status::Unsatisfiable);
    CHECK(Search(parse_wcnf("h 1 2 0\nh -1 2 0\nh 1 -2 0\nh -1 -2 0\n")).run().status ==
          Status::Unsatisfiable);
    CHECK(Search(parse_wcnf("h 0\n1 1 0\n")).run().status == Status::Unsatisfiable);
}

TEST(search_handles_trivial_instances) {
    const SearchResult empty = Search(parse_wcnf("")).run();
    CHECK(empty.status == Status::Optimum && empty.score == 0 && empty.assignment.empty());
    const SearchResult constants = Search(parse_wcnf("2 1 -1 0\n4 0\n")).run();
    CHECK(constants.status == Status::Optimum && constants.score == 2);
    const SearchResult hard_only = Search(parse_wcnf("h 1 2 0\nh -1 0\n")).run();
    CHECK(hard_only.status == Status::Optimum && hard_only.score == 0);
    CHECK((hard_only.assignment == Assignment{0, 1}));
}

TEST(search_solves_maxcut_triangle) {
    const Instance inst = parse_wcnf("3 3\n1 2 1\n2 3 -2\n1 3 4\n", InputFormat::MaxCut);
    const SearchResult r = Search(inst).run();
    CHECK(r.status == Status::Optimum);
    CHECK(r.score - inst.cut_offset == 5);
}

TEST(search_reports_each_improvement) {
    const Instance inst = parse_wcnf("1 1 0\n1 2 0\n1 3 0\n");
    std::vector<Weight> costs;
    const SearchResult r = Search(inst).run([&](Weight cost) { costs.push_back(cost); });
    CHECK(!costs.empty());
    for (std::size_t i = 1; i < costs.size(); ++i) CHECK(costs[i] < costs[i - 1]);
    CHECK(costs.back() == inst.total_soft_weight() - r.score);
    CHECK(r.score == 3);
}

TEST(search_prunes_with_the_bound) {
    // Ten unit clauses (x_i): the first leaf is optimal only after the false
    // branches are tried, and the bound must keep the tree far below 2^11.
    Instance inst;
    for (Var v = 0; v < 10; ++v) {
        std::vector<Lit> lits{make_lit(v, false)};
        inst.add_clause(lits, 1, false);
    }
    const SearchResult r = Search(inst).run();
    CHECK(r.score == 10);
    CHECK(r.stats.nodes < 200);
}

TEST(search_matches_enumeration) {
    std::mt19937_64 rng(2024);
    for (int round = 0; round < 400; ++round) {
        const Instance inst = random_instance(rng);
        const Weight best = enumerate_optimum(inst);
        const SearchResult r = Search(inst).run();
        if (best < 0) {
            CHECK(r.status == Status::Unsatisfiable);
            continue;
        }
        CHECK(r.status == Status::Optimum);
        CHECK(r.score == best);
        const Evaluation e = evaluate(inst, r.assignment);
        CHECK(e.hard_satisfied);
        CHECK(e.score == r.score);
    }
}
