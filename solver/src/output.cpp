#include "output.hpp"

#include <string>

#include "check.hpp"

namespace accusolver {

void write_cost_line(std::ostream& out, Weight cost) { out << "o " << cost << "\n"; }

void write_result(std::ostream& out, const Instance& instance, Status status,
                  const Assignment* assignment) {
    Evaluation e;
    if (assignment != nullptr) {
        e = evaluate(instance, *assignment);
        ACCUSOLVER_CHECK(e.hard_satisfied);
        write_cost_line(out, e.cost);
    }
    switch (status) {
        case Status::Optimum: out << "s OPTIMUM FOUND\n"; break;
        case Status::Unsatisfiable: out << "s UNSATISFIABLE\n"; break;
        case Status::Unknown: out << "s UNKNOWN\n"; break;
    }
    if (assignment == nullptr) return;
    std::string v = "v";
    for (Var x = 0; x < instance.num_vars; ++x) {
        v += ' ';
        if ((*assignment)[x] == 0) v += '-';
        v += std::to_string(x + 1);
    }
    out << v << "\n";
    out << "c score " << e.score << "\n";
    if (instance.from_maxcut) out << "c cut " << e.score - instance.cut_offset << "\n";
}

}  // namespace accusolver
