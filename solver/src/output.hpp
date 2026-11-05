#pragma once

#include <ostream>

#include "instance.hpp"

namespace accusolver {

// The status of a run, printed as the "s" line of the MaxSAT Evaluation
// output format.
enum class Status { Optimum, Unsatisfiable, Unknown };

// Prints an "o" line: the cost of a new best assignment.
void write_cost_line(std::ostream& out, Weight cost);

// Prints the final result. If an assignment is given (it may be null), this
// prints its "o" line, then the "s" line, then its "v" line as a list of
// DIMACS literals, then comment lines with our score and, for Max-Cut input,
// the cut value. The MaxSAT Evaluation uses only the last "o" line, so
// repeating it here is safe.
void write_result(std::ostream& out, const Instance& instance, Status status,
                  const Assignment* assignment);

}  // namespace accusolver
