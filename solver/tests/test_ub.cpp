#include <cstdint>
#include <random>
#include <vector>

#include "options.hpp"
#include "preprocess.hpp"
#include "reader.hpp"
#include "search.hpp"
#include "testing.hpp"

using namespace accusolver;

namespace {

Instance random_instance(std::mt19937_64& rng, std::uint32_t max_vars, int max_len) {
    Instance inst;
    const std::uint32_t n = 1 + static_cast<std::uint32_t>(rng() % max_vars);
    const int m = static_cast<int>(rng() % (6 * n + 1));
    const Weight max_weight = rng() % 2 == 0 ? 1 : 20;
    std::vector<Lit> lits;
    for (int i = 0; i < m; ++i) {
        lits.clear();
        const int k = 1 + static_cast<int>(rng() % static_cast<std::uint64_t>(max_len));
        for (int j = 0; j < k; ++j) lits.push_back(make_lit(static_cast<Var>(rng() % n), (rng() & 1) != 0));
        inst.add_clause(lits, 1 + static_cast<Weight>(rng() % static_cast<std::uint64_t>(max_weight)),
                        rng() % 8 == 0);
    }
    inst.num_vars = n;
    return inst;
}

// The best score of a completion that sets the given literals, or -1.
Weight best_completion(const Instance& inst, const std::vector<Lit>& fixed) {
    Weight best = -1;
    Assignment a(inst.num_vars);
    for (std::uint64_t mask = 0; mask < (std::uint64_t{1} << inst.num_vars); ++mask) {
        for (Var v = 0; v < inst.num_vars; ++v) a[v] = (mask >> v) & 1;
        bool agrees = true;
        for (Lit l : fixed) agrees = agrees && ((a[var_of(l)] != 0) != is_negative(l));
        if (!agrees) continue;
        const Evaluation e = evaluate(inst, a);
        if (e.hard_satisfied && e.score > best) best = e.score;
    }
    return best;
}

const UbMode kModes[] = {UbMode::Trivial, UbMode::Units, UbMode::Subsets, UbMode::Failed};

}  // namespace

TEST(ub_is_an_upper_bound_at_random_nodes) {
    std::mt19937_64 rng(4242);
    for (int round = 0; round < 600; ++round) {
        const Instance inst = random_instance(rng, 9, round % 2 == 0 ? 2 : 4);
        std::vector<Lit> decisions;
        const int depth = static_cast<int>(rng() % (inst.num_vars + 1));
        for (int i = 0; i < depth; ++i) {
            decisions.push_back(make_lit(static_cast<Var>(rng() % inst.num_vars), (rng() & 1) != 0));
        }
        const Weight best = best_completion(inst, decisions);
        Weight previous = -1;
        for (const UbMode mode : kModes) {
            const Weight ub = Search(inst, SearchOptions{mode, 0}).ub_after(decisions);
            if (ub < 0) continue;  // a decision contradicts the earlier ones
            CHECK(ub >= best);
            // Each mode is at least as strong as the previous one.
            if (previous >= 0) CHECK(ub <= previous);
            previous = ub;
        }
    }
}

TEST(search_is_exact_with_every_ub) {
    std::mt19937_64 rng(777);
    for (int round = 0; round < 300; ++round) {
        const Instance inst = random_instance(rng, 10, round % 3 == 0 ? 4 : 2);
        const Weight best = best_completion(inst, {});
        const Instance pre = preprocess(inst);
        for (const UbMode mode : kModes) {
            for (const Weight gate : {Weight{0}, Weight{3}}) {
                for (const Instance* work : {&inst, &pre}) {
                    const SearchResult r = Search(*work, SearchOptions{mode, gate}).run();
                    if (best < 0) {
                        CHECK(r.status == Status::Unsatisfiable);
                        continue;
                    }
                    CHECK(r.status == Status::Optimum && r.score == best);
                    const Evaluation e = evaluate(inst, r.assignment);
                    CHECK(e.hard_satisfied && e.score == best);
                }
            }
        }
    }
}

TEST(stronger_ub_prunes_more) {
    // Max-Cut on a 5-cycle with a chord: the subset UB never needs more
    // nodes than unit cancellation alone.
    const Instance inst =
        read_instance("5 6\n1 2 1\n2 3 1\n3 4 1\n4 5 1\n5 1 1\n1 3 1\n", InputFormat::MaxCut).instance;
    std::uint64_t previous = 0;
    for (const UbMode mode : kModes) {
        const SearchResult r = Search(inst, SearchOptions{mode, 0}).run();
        CHECK(r.status == Status::Optimum && r.score - inst.cut_offset == 5);
        if (previous > 0) CHECK(r.stats.nodes <= previous);
        previous = r.stats.nodes;
    }
}

TEST(parses_ub_options) {
    const auto r = parse_options({"--ub=failed", "--ub-gate=7", "--no-preprocess", "x.wcnf"});
    CHECK(r.error.empty());
    CHECK(r.options.search.ub == UbMode::Failed);
    CHECK(r.options.search.ub_gate == 7);
    CHECK(!r.options.preprocess);
    CHECK(parse_options({"x"}).options.search.ub == UbMode::Failed);
    CHECK(!parse_options({"--ub=lp"}).error.empty());
    CHECK(!parse_options({"--ub-gate=x"}).error.empty());
}
