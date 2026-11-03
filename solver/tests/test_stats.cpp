#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

#include "json.hpp"
#include "reader.hpp"
#include "search.hpp"
#include "testing.hpp"

using namespace msolver;

namespace {

Instance random_instance(std::mt19937_64& rng) {
    Instance inst;
    const std::uint32_t n = static_cast<std::uint32_t>(rng() % 11);
    const int m = n == 0 ? 0 : static_cast<int>(rng() % (5 * n + 1));
    std::vector<Lit> lits;
    for (int i = 0; i < m; ++i) {
        lits.clear();
        const int k = 1 + static_cast<int>(rng() % 3);
        for (int j = 0; j < k; ++j) lits.push_back(make_lit(static_cast<Var>(rng() % n), (rng() & 1) != 0));
        inst.add_clause(lits, 1 + static_cast<Weight>(rng() % 10), rng() % 5 == 0);
    }
    inst.num_vars = n;
    return inst;
}

}  // namespace

TEST(stats_count_a_full_binary_tree) {
    std::mt19937_64 rng(31337);
    const UbMode modes[] = {UbMode::Trivial, UbMode::Units, UbMode::Subsets, UbMode::Failed};
    for (int round = 0; round < 200; ++round) {
        const Instance inst = random_instance(rng);
        for (const UbMode mode : modes) {
            // The default branching, and the pruning constraints with Jeroslow-Wang.
            const bool prune = round % 2 == 1;
            const bool sum = round % 4 == 3;
            const bool propagate = prune && round % 8 < 4;
            const SearchOptions opt{mode, 0, prune ? ValueOrder::JeroslowWang : ValueOrder::False, prune, sum,
                                    propagate};
            const SearchStats s = Search(inst, opt).run().stats;
            const std::uint64_t terminal = s.prunes_hard + s.prunes_constraint + s.prunes_sum + s.prunes_ub +
                                           s.prunes_subsets + s.improvements;
            // Every node branches into two children or is terminal.
            CHECK(terminal == s.internal + 1);
            CHECK(s.nodes == s.internal + terminal);
            // The terminal nodes partition the 2^n assignments.
            CHECK(std::fabs(s.progress - 1.0) < 1e-12);
            CHECK(s.max_depth <= inst.num_vars);
            if (mode < UbMode::Subsets) CHECK(s.subsets == 0 && s.prunes_subsets == 0);
            if (!prune) CHECK(s.constraints == 0 && s.prunes_constraint == 0);
            if (!sum) CHECK(s.prunes_sum == 0);
            if (!propagate) CHECK(s.forced_constraint == 0);
            CHECK(s.time_ub >= 0.0 && s.time_propagate >= 0.0);
        }
    }
}

TEST(stats_count_forced_literals_and_conflicts) {
    // x1 forces x2 forces x3 through hard clauses.
    const Instance inst = read_instance("h -1 2 0\nh -2 3 0\n1 1 0\n1 -3 0\n", InputFormat::Auto).instance;
    const SearchStats s = Search(inst).run().stats;
    CHECK(s.forced >= 2);
    const SearchStats unsat = Search(read_instance("h 1 0\nh -1 0\n", InputFormat::Auto).instance).run().stats;
    CHECK(unsat.nodes == 1 && unsat.prunes_hard == 1 && unsat.progress == 1.0);
}

TEST(json_quotes_strings) {
    CHECK(json_quote("plain") == "\"plain\"");
    CHECK(json_quote("a\"b\\c") == "\"a\\\"b\\\\c\"");
    CHECK(json_quote("x\ny\t") == "\"x\\ny\\t\"");
    CHECK(json_quote(std::string(1, '\x01')) == "\"\\u0001\"");
}

TEST(json_object_writes_flat_values) {
    JsonObject o;
    o.add_string("s", "v").add_int("i", -3).add_uint("u", 7).add_real("r", 0.5).add_bool("b", true)
        .add_real("bad", std::nan(""));
    CHECK(o.str() == "{\"s\":\"v\",\"i\":-3,\"u\":7,\"r\":0.5,\"b\":true,\"bad\":null}");
}
