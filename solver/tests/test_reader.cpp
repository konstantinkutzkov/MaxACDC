#include <string>
#include <vector>

#include "reader.hpp"
#include "testing.hpp"

using namespace accusolver;

namespace {

// The clause as DIMACS literals, sorted as stored.
std::vector<long long> dimacs(const Instance& inst, std::size_t i) {
    std::vector<long long> out;
    for (Lit l : inst.clause(i)) out.push_back(to_dimacs(l));
    return out;
}

const std::string kData = ACCUSOLVER_TEST_DATA_DIR;

}  // namespace

TEST(reads_new_wcnf) {
    const auto r = read_instance("c comment\nh 1 -2 0\n3 2 3 0\n5 -1 0\n", InputFormat::Auto);
    CHECK(r.error.empty());
    const Instance& inst = r.instance;
    CHECK(inst.num_vars == 3);
    CHECK(inst.num_clauses() == 3);
    CHECK(inst.num_hard() == 1);
    CHECK(inst.hard[0] == 1 && inst.weight[0] == 0);
    CHECK((dimacs(inst, 0) == std::vector<long long>{1, -2}));
    CHECK(inst.weight[1] == 3 && inst.weight[2] == 5);
    CHECK(inst.total_soft_weight() == 8);
}

TEST(reads_old_wcnf_with_top) {
    const auto r = read_instance("p wcnf 3 3 10\n10 1 2 0\n4 -1 0\n12 3 0\n", InputFormat::Auto);
    CHECK(r.error.empty());
    const Instance& inst = r.instance;
    CHECK(inst.num_clauses() == 3);
    CHECK(inst.hard[0] == 1 && inst.hard[1] == 0 && inst.hard[2] == 1);
    CHECK(inst.total_soft_weight() == 4);
}

TEST(reads_old_wcnf_without_top) {
    const auto r = read_instance("p wcnf 2 2\n3 1 0\n4 -2 0\n", InputFormat::Auto);
    CHECK(r.error.empty());
    CHECK(r.instance.num_hard() == 0);
    CHECK(r.instance.total_soft_weight() == 7);
}

TEST(old_and_new_wcnf_files_agree) {
    const auto a = read_instance_file(kData + "/example.wcnf", InputFormat::Auto);
    const auto b = read_instance_file(kData + "/example_old.wcnf", InputFormat::Auto);
    CHECK(a.error.empty() && b.error.empty());
    CHECK(a.instance.num_vars == 4 && b.instance.num_vars == 4);
    CHECK(a.instance.lits == b.instance.lits);
    CHECK(a.instance.start == b.instance.start);
    CHECK(a.instance.weight == b.instance.weight);
    CHECK(a.instance.hard == b.instance.hard);
}

TEST(reads_cnf_as_soft_clauses) {
    const auto r = read_instance("p cnf 3 2\n1 -2 0\n2 3 0\n", InputFormat::Auto);
    CHECK(r.error.empty());
    CHECK(r.instance.num_clauses() == 2);
    CHECK(r.instance.num_hard() == 0);
    CHECK(r.instance.weight[0] == 1 && r.instance.weight[1] == 1);
}

TEST(cnf_extension_selects_cnf_without_header) {
    const auto r = read_instance_file(kData + "/headerless.cnf", InputFormat::Auto);
    CHECK(r.error.empty());
    CHECK(r.instance.num_clauses() == 2);
    CHECK(r.instance.total_soft_weight() == 2);
}

TEST(clause_may_span_lines) {
    const auto r = read_instance("p cnf 3 1\n1 -2\n3 0\n", InputFormat::Auto);
    CHECK(r.error.empty());
    CHECK((dimacs(r.instance, 0) == std::vector<long long>{1, -2, 3}));
}

TEST(normalizes_clauses) {
    const auto r = read_instance(
        "h 1 -1 0\n"      // hard tautology: dropped
        "2 2 -2 0\n"      // soft tautology: satisfied constant
        "4 0\n"           // empty soft clause: falsified constant
        "1 3 3 -4 3 0\n"  // repeated literals merged
        "0 1 0\n",        // weight 0: dropped
        InputFormat::Auto);
    CHECK(r.error.empty());
    const Instance& inst = r.instance;
    CHECK(inst.num_clauses() == 1);
    CHECK((dimacs(inst, 0) == std::vector<long long>{3, -4}));
    CHECK(inst.satisfied_constant == 2);
    CHECK(inst.falsified_constant == 4);
    CHECK(inst.total_soft_weight() == 7);
    CHECK(!inst.hard_conflict);
    CHECK(inst.num_vars == 4);
}

TEST(empty_hard_clause_is_a_conflict) {
    const auto r = read_instance("h 0\n1 1 0\n", InputFormat::Auto);
    CHECK(r.error.empty());
    CHECK(r.instance.hard_conflict);
}

TEST(stops_at_percent_line) {
    const auto r = read_instance("p cnf 2 1\n1 2 0\n%\n0\n", InputFormat::Auto);
    CHECK(r.error.empty());
    CHECK(r.instance.num_clauses() == 1);
}

TEST(rejects_malformed_input) {
    CHECK(!read_instance("h 1 2\n", InputFormat::Auto).error.empty());
    CHECK(!read_instance("-3 1 0\n", InputFormat::Auto).error.empty());
    CHECK(!read_instance("1 x 0\n", InputFormat::Auto).error.empty());
    CHECK(!read_instance("p wcnf 2 1 5\nh 1 0\n", InputFormat::Auto).error.empty());
    CHECK(!read_instance("p cnf 2\n1 0\n", InputFormat::Auto).error.empty());
    CHECK(!read_instance("1 1 0\np wcnf 1 1\n", InputFormat::Auto).error.empty());
    CHECK(!read_instance("p cnf 2 1\n1 0\n", InputFormat::Wcnf).error.empty());
    CHECK(!read_instance("1 4294967296 0\n", InputFormat::Auto).error.empty());
}

TEST(rejects_weight_overflow) {
    const auto r = read_instance("9223372036854775807 1 0\n1 2 0\n", InputFormat::Auto);
    CHECK(!r.error.empty());
}

TEST(error_names_the_line) {
    const auto r = read_instance("c ok\nh 1 0\n1 y 0\n", InputFormat::Auto);
    CHECK(r.error.find("line 3") != std::string::npos);
}

TEST(reads_maxcut_edge_list) {
    const auto r = read_instance_file(kData + "/triangle.mc", InputFormat::MaxCut);
    CHECK(r.error.empty());
    const Instance& inst = r.instance;
    CHECK(inst.num_vars == 3);
    CHECK(inst.num_clauses() == 6);
    CHECK(inst.from_maxcut);
    CHECK(inst.cut_offset == 9);
    // Edges (1,2,1), (2,3,-2), (1,3,4): compare with the cut computed directly.
    const int edges[3][3] = {{0, 1, 1}, {1, 2, -2}, {0, 2, 4}};
    for (int mask = 0; mask < 8; ++mask) {
        Assignment a(3);
        for (int v = 0; v < 3; ++v) a[v] = (mask >> v) & 1;
        Weight cut = 0;
        for (const auto& e : edges) {
            if (a[e[0]] != a[e[1]]) cut += e[2];
        }
        CHECK(evaluate(inst, a).score - inst.cut_offset == cut);
    }
}

TEST(maxcut_skips_loops_and_zero_weights) {
    const auto r = read_instance("2 3\n1 1 5\n1 2 0\n1 2 3.0\n", InputFormat::MaxCut);
    CHECK(r.error.empty());
    CHECK(r.instance.num_clauses() == 2);
    CHECK(r.instance.cut_offset == 3);
}

TEST(maxcut_rejects_malformed_input) {
    CHECK(!read_instance("2 2\n1 2 1\n", InputFormat::MaxCut).error.empty());
    CHECK(!read_instance("2 1\n1 3 1\n", InputFormat::MaxCut).error.empty());
    CHECK(!read_instance("2 1\n1 2 2.5\n", InputFormat::MaxCut).error.empty());
    CHECK(!read_instance("2 1 7\n1 2 1\n", InputFormat::MaxCut).error.empty());
}
