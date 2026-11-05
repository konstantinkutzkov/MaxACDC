#include <cstdint>
#include <random>
#include <vector>

#include "local_search.hpp"
#include "options.hpp"
#include "reader.hpp"
#include "search.hpp"
#include "testing.hpp"

using namespace accusolver;

namespace {

Instance random_instance(std::mt19937_64& rng, std::uint32_t max_vars) {
    Instance inst;
    const std::uint32_t n = 1 + static_cast<std::uint32_t>(rng() % max_vars);
    const int m = static_cast<int>(rng() % (5 * n + 1));
    std::vector<Lit> lits;
    for (int i = 0; i < m; ++i) {
        lits.clear();
        const int k = static_cast<int>(rng() % 5);
        for (int j = 0; j < k; ++j) lits.push_back(make_lit(static_cast<Var>(rng() % n), (rng() & 1) != 0));
        inst.add_clause(lits, 1 + static_cast<Weight>(rng() % 50), rng() % 4 == 0);
    }
    inst.num_vars = n;
    return inst;
}

Assignment random_assignment(std::mt19937_64& rng, std::uint32_t n) {
    Assignment a(n);
    for (auto& value : a) value = static_cast<std::uint8_t>(rng() & 1);
    return a;
}

// The number of satisfied hard clauses and the satisfied soft weight.
OneFlip::Gain objective(const Instance& inst, const Assignment& a) {
    OneFlip::Gain g;
    for (std::size_t c = 0; c < inst.num_clauses(); ++c) {
        bool sat = false;
        for (Lit l : inst.clause(c)) sat = sat || ((a[var_of(l)] != 0) != is_negative(l));
        if (!sat) continue;
        if (inst.hard[c]) {
            ++g.hard;
        } else {
            g.soft += inst.weight[c];
        }
    }
    return g;
}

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

}  // namespace

TEST(one_flip_gains_match_their_definition) {
    std::mt19937_64 rng(77);
    for (int round = 0; round < 150; ++round) {
        const Instance inst = random_instance(rng, 12);
        OneFlip ls(inst);
        Assignment a = random_assignment(rng, inst.num_vars);
        ls.reset(a);
        for (int step = 0; step < 40; ++step) {
            CHECK(ls.consistent());
            const OneFlip::Gain before = objective(inst, ls.assignment());
            for (Var v = 0; v < inst.num_vars; ++v) {
                Assignment b = ls.assignment();
                b[v] ^= 1;
                const OneFlip::Gain after = objective(inst, b);
                const OneFlip::Gain expected{after.hard - before.hard, after.soft - before.soft};
                CHECK(ls.gain(v) == expected);
            }
            ls.flip(static_cast<Var>(rng() % inst.num_vars));
        }
    }
}

TEST(climb_ends_in_a_local_optimum) {
    std::mt19937_64 rng(5);
    for (int round = 0; round < 100; ++round) {
        const Instance inst = random_instance(rng, 30);
        OneFlip ls(inst);
        ls.reset(random_assignment(rng, inst.num_vars));
        ls.climb(1000000);
        CHECK(ls.consistent());
        for (Var v = 0; v < inst.num_vars; ++v) CHECK(!ls.gain(v).positive());
    }
}

TEST(local_search_finds_feasible_assignments) {
    const Instance inst = read_instance("h 1 2 0\n3 -1 0\n2 -2 3 0\n1 -3 4 0\n", InputFormat::Auto).instance;
    const LocalSearchResult r = local_search(inst, 20, 1);
    CHECK(r.found);
    CHECK(evaluate(inst, r.assignment).hard_satisfied);
    CHECK(r.score == 6);

    const Instance unsat = read_instance("h 1 0\nh -1 0\n1 2 0\n", InputFormat::Auto).instance;
    CHECK(!local_search(unsat, 20, 1).found);
}

TEST(local_search_scores_and_search_with_incumbent_agree) {
    std::mt19937_64 rng(31);
    for (int round = 0; round < 300; ++round) {
        const Instance inst = random_instance(rng, 10);
        const Weight best = enumerate_optimum(inst);
        const LocalSearchResult ls = local_search(inst, 5, round);
        const SearchResult plain = Search(inst).run();
        if (best < 0) {
            CHECK(!ls.found);
            CHECK(plain.status == Status::Unsatisfiable);
            continue;
        }
        if (!ls.found) continue;
        const Evaluation e = evaluate(inst, ls.assignment);
        CHECK(e.hard_satisfied && e.score == ls.score);
        CHECK(ls.score <= best);

        Search seeded(inst);
        seeded.set_incumbent(ls.assignment, ls.score);
        const SearchResult r = seeded.run();
        CHECK(r.status == Status::Optimum && r.score == best);
        CHECK(evaluate(inst, r.assignment).score == best);
        // A higher starting LB only prunes more: the static order keeps the
        // seeded tree inside the plain one.
        CHECK(r.stats.nodes <= plain.stats.nodes);
    }
}

TEST(parses_local_search_options) {
    const auto r = parse_options({"--ls", "--ls-restarts=5", "--ls-seed=7", "x.wcnf"});
    CHECK(r.error.empty());
    CHECK(r.options.ls && r.options.ls_restarts == 5 && r.options.ls_seed == 7);
    CHECK(!parse_options({"--ls-restarts=-1"}).error.empty());
    CHECK(!parse_options({"--ls-restarts="}).error.empty());
    CHECK(!parse_options({"--ls-seed=abc"}).error.empty());
}
