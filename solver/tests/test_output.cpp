#include <sstream>

#include "output.hpp"
#include "reader.hpp"
#include "testing.hpp"

using namespace accusolver;

TEST(writes_optimum_with_assignment) {
    const auto r = read_instance("h 1 2 0\n3 -1 0\n2 -2 3 0\n1 -3 4 0\n", InputFormat::Auto);
    CHECK(r.error.empty());
    const Assignment a{0, 1, 0, 0};
    std::ostringstream out;
    write_result(out, r.instance, Status::Optimum, &a);
    CHECK(out.str() == "o 2\ns OPTIMUM FOUND\nv -1 2 -3 -4\nc score 4\n");
}

TEST(writes_unsatisfiable_without_assignment) {
    const auto r = read_instance("h 0\n", InputFormat::Auto);
    std::ostringstream out;
    write_result(out, r.instance, Status::Unsatisfiable, nullptr);
    CHECK(out.str() == "s UNSATISFIABLE\n");
}

TEST(writes_cut_value_for_maxcut) {
    const auto r = read_instance("2 1\n1 2 5\n", InputFormat::MaxCut);
    CHECK(r.error.empty());
    const Assignment a{1, 0};
    std::ostringstream out;
    write_result(out, r.instance, Status::Unknown, &a);
    CHECK(out.str() == "o 0\ns UNKNOWN\nv 1 -2\nc score 10\nc cut 5\n");
}

TEST(writes_cost_line) {
    std::ostringstream out;
    write_cost_line(out, 17);
    CHECK(out.str() == "o 17\n");
}
