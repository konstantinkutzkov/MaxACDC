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

Instance parse(const char* text) { return read_instance(text, InputFormat::Auto).instance; }

SearchOptions options(UbMode ub, ValueOrder value, bool prune, bool sum_check = false, bool propagate = false) {
    SearchOptions opt;
    opt.ub = ub;
    opt.value = value;
    opt.prune = prune;
    opt.sum_check = sum_check;
    opt.propagate = propagate;
    return opt;
}

// Random weighted partial Max-k-SAT. One clause in hard_one_in is hard.
Instance random_instance(std::mt19937_64& rng, int max_len, int hard_one_in) {
    Instance inst;
    const std::uint32_t n = 1 + static_cast<std::uint32_t>(rng() % 10);
    const int m = static_cast<int>(rng() % (6 * n + 1));
    const Weight max_weight = rng() % 2 == 0 ? 1 : 20;
    std::vector<Lit> lits;
    for (int i = 0; i < m; ++i) {
        lits.clear();
        const int k = 1 + static_cast<int>(rng() % static_cast<std::uint64_t>(max_len));
        for (int j = 0; j < k; ++j) lits.push_back(make_lit(static_cast<Var>(rng() % n), (rng() & 1) != 0));
        inst.add_clause(lits, 1 + static_cast<Weight>(rng() % static_cast<std::uint64_t>(max_weight)),
                        rng() % static_cast<std::uint64_t>(hard_one_in) == 0);
    }
    inst.num_vars = n;
    return inst;
}

// An optimal assignment by evaluating every assignment, and its score; the
// score is -1 if no assignment satisfies the hard clauses.
Weight enumerate_optimum(const Instance& inst, Assignment* best_assignment = nullptr) {
    Weight best = -1;
    Assignment a(inst.num_vars);
    for (std::uint64_t mask = 0; mask < (std::uint64_t{1} << inst.num_vars); ++mask) {
        for (Var v = 0; v < inst.num_vars; ++v) a[v] = (mask >> v) & 1;
        const Evaluation e = evaluate(inst, a);
        if (e.hard_satisfied && e.score > best) {
            best = e.score;
            if (best_assignment) *best_assignment = a;
        }
    }
    return best;
}

const UbMode kModes[] = {UbMode::Trivial, UbMode::Units, UbMode::Subsets, UbMode::Failed};

}  // namespace

TEST(prune_removes_dominated_branches) {
    // (x1) with weight 2 dominates (-x1 | x2): C(x1) on the branch x1 = 0 has
    // the right-hand side 1 - 2 - 1 < 0. Below x1 = 1, the units (-x1 | x2)
    // and (-x2) tie, and C(x2) on the branch x2 = 0 has 1 - 1 - 1 < 0.
    const Instance inst = parse("2 1 0\n1 -1 2 0\n1 -2 0\n");
    const SearchResult r = Search(inst, options(UbMode::Trivial, ValueOrder::JeroslowWang, true)).run();
    CHECK(r.status == Status::Optimum && r.score == 3);
    CHECK((r.assignment == Assignment{1, 1}));
    CHECK(r.stats.constraints == 2 && r.stats.prunes_constraint == 2);
    CHECK(r.stats.nodes == 5 && r.stats.improvements == 1);
}

TEST(constraint_is_skipped_when_the_flip_breaks_a_hard_clause) {
    // x1 = 1 is preferred, but the hard clause (-x1 | x2) and (-x2) with
    // weight 2 make x1 = 0 optimal. Flipping x1 to 1 there falsifies the hard
    // clause, so C(x1) would wrongly empty the branch x1 = 0.
    const Instance inst = parse("1 1 0\nh -1 2 0\n2 -2 0\n");
    for (const UbMode ub : kModes) {
        const SearchResult r = Search(inst, options(ub, ValueOrder::JeroslowWang, true)).run();
        CHECK(r.status == Status::Optimum && r.score == 2);
        CHECK((r.assignment == Assignment{0, 0}));
        CHECK(r.stats.skipped_hard >= 1);
    }
}

TEST(jeroslow_wang_prefers_the_better_value) {
    // With unit clauses only, the preferred values give the optimum at the
    // first leaf. The heavier unit decides: J(x4) = 1 > J(-x4) = 1/2.
    const Instance inst = parse("1 1 0\n1 -2 0\n1 3 0\n2 4 0\n1 -4 0\n");
    const SearchResult jw = Search(inst, options(UbMode::Trivial, ValueOrder::JeroslowWang, false)).run();
    CHECK(jw.score == 5 && jw.stats.improvements == 1);
    CHECK((jw.assignment == Assignment{1, 0, 1, 1}));
    const SearchResult first_false = Search(inst, options(UbMode::Trivial, ValueOrder::False, false)).run();
    CHECK(first_false.score == 5 && first_false.stats.improvements > 1);
}

TEST(prune_is_exact) {
    std::mt19937_64 rng(1212);
    std::uint64_t prunes = 0;
    std::uint64_t sum_prunes = 0;
    std::uint64_t forced = 0;
    for (int round = 0; round < 300; ++round) {
        const Instance inst = random_instance(rng, round % 3 == 0 ? 4 : 2, round % 2 == 0 ? 3 : 10);
        const Weight best = enumerate_optimum(inst);
        const Instance pre = preprocess(inst);
        for (const UbMode mode : kModes) {
            for (const ValueOrder value : {ValueOrder::False, ValueOrder::JeroslowWang}) {
                for (const Instance* work : {&inst, &pre}) {
                    const bool sum = (round + static_cast<int>(mode)) % 2 == 0;
                    const bool propagate = (round / 2 + static_cast<int>(mode)) % 2 == 0;
                    const SearchResult r = Search(*work, options(mode, value, true, sum, propagate)).run();
                    prunes += r.stats.prunes_constraint;
                    sum_prunes += r.stats.prunes_sum;
                    forced += r.stats.forced_constraint;
                    if (!sum) CHECK(r.stats.prunes_sum == 0);
                    if (!propagate) CHECK(r.stats.forced_constraint == 0);
                    if (best < 0) {
                        CHECK(r.status == Status::Unsatisfiable);
                        continue;
                    }
                    CHECK(r.status == Status::Optimum && r.score == best);
                    if (r.status != Status::Optimum) continue;  // no assignment to evaluate
                    const Evaluation e = evaluate(inst, r.assignment);
                    CHECK(e.hard_satisfied && e.score == best);
                }
            }
        }
    }
    CHECK(prunes > 0 && sum_prunes > 0 && forced > 0);
}

TEST(prune_only_removes_nodes_given_the_optimum) {
    // With an optimal incumbent the LB never changes, so the constraints, and
    // then the sum check, can only cut subtrees out of the same tree.
    std::mt19937_64 rng(3434);
    for (int round = 0; round < 300; ++round) {
        const Instance inst = random_instance(rng, round % 2 == 0 ? 2 : 3, 6);
        Assignment optimum;
        const Weight best = enumerate_optimum(inst, &optimum);
        if (best < 0) continue;
        for (const UbMode mode : kModes) {
            for (const ValueOrder value : {ValueOrder::False, ValueOrder::JeroslowWang}) {
                Search plain(inst, options(mode, value, false));
                plain.set_incumbent(optimum, best);
                Search pruned(inst, options(mode, value, true));
                pruned.set_incumbent(optimum, best);
                Search summed(inst, options(mode, value, true, true));
                summed.set_incumbent(optimum, best);
                const SearchResult a = plain.run();
                const SearchResult b = pruned.run();
                const SearchResult c = summed.run();
                CHECK(a.score == best && b.score == best && c.score == best);
                CHECK(b.stats.nodes <= a.stats.nodes);
                CHECK(c.stats.nodes <= b.stats.nodes);
            }
        }
    }
}

TEST(parses_value_and_prune_options) {
    const auto r = parse_options({"--value=jw", "--prune", "--sum-check", "--propagate", "x.wcnf"});
    CHECK(r.error.empty());
    CHECK(r.options.search.value == ValueOrder::JeroslowWang);
    CHECK(r.options.search.prune && r.options.search.sum_check && r.options.search.propagate);
    const auto defaults = parse_options({"x"});
    CHECK(defaults.options.search.value == ValueOrder::False && !defaults.options.search.prune);
    CHECK(!defaults.options.search.sum_check && !defaults.options.search.propagate);
    CHECK(parse_options({"--value=false"}).options.search.value == ValueOrder::False);
    CHECK(!parse_options({"--value=true"}).error.empty());
}
