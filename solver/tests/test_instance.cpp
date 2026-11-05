#include "instance.hpp"
#include "literal.hpp"
#include "reader.hpp"
#include "testing.hpp"

using namespace accusolver;

TEST(dimacs_literals_round_trip) {
    for (std::int64_t d : {1, -1, 7, -7, 1000}) {
        CHECK(to_dimacs(from_dimacs(d)) == d);
    }
    CHECK(from_dimacs(3) == make_lit(2, false));
    CHECK(from_dimacs(-3) == make_lit(2, true));
    CHECK(negate(from_dimacs(5)) == from_dimacs(-5));
    CHECK(var_of(from_dimacs(-5)) == 4);
}

TEST(evaluates_assignments) {
    // h (1 | 2), 3 (-1), 2 (-2 | 3), 1 (-3 | 4)
    const auto r = read_instance("h 1 2 0\n3 -1 0\n2 -2 3 0\n1 -3 4 0\n", InputFormat::Auto);
    CHECK(r.error.empty());
    const Instance& inst = r.instance;

    const Evaluation all_false = evaluate(inst, Assignment{0, 0, 0, 0});
    CHECK(!all_false.hard_satisfied);
    CHECK(all_false.score == 6);
    CHECK(all_false.cost == 0);

    const Evaluation e = evaluate(inst, Assignment{0, 1, 0, 0});
    CHECK(e.hard_satisfied);
    CHECK(e.score == 4);
    CHECK(e.cost == 2);

    for (int mask = 0; mask < 16; ++mask) {
        Assignment a(4);
        for (int v = 0; v < 4; ++v) a[v] = (mask >> v) & 1;
        const Evaluation ev = evaluate(inst, a);
        CHECK(ev.score + ev.cost == inst.total_soft_weight());
    }
}

TEST(constants_enter_score_and_cost) {
    const auto r = read_instance("2 1 -1 0\n4 0\n1 1 0\n", InputFormat::Auto);
    CHECK(r.error.empty());
    const Evaluation e = evaluate(r.instance, Assignment{0});
    CHECK(e.score == 2);
    CHECK(e.cost == 5);
}
