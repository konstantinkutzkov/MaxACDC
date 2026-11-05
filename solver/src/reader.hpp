#pragma once

#include <string>
#include <string_view>

#include "instance.hpp"

namespace accusolver {

// Auto recognizes WCNF in both formats and CNF. A Max-Cut edge list must be
// requested explicitly, because its first line can look like a soft clause.
enum class InputFormat { Auto, Wcnf, Cnf, MaxCut };

// The instance, or an error message that names the line.
struct ReadResult {
    Instance instance;
    std::string error;  // empty on success
};

// Reads an instance from text.
//  - WCNF, 2022 format: no header, "h l1 ... lk 0" is a hard clause and
//    "w l1 ... lk 0" a soft clause of weight w.
//  - WCNF, old format: header "p wcnf n m top"; a clause of weight >= top is
//    hard. Without top, every clause is soft.
//  - CNF: header "p cnf n m"; every clause is soft with weight 1.
//  - Max-Cut: first line "n m", then m lines "i j w". An edge of weight w > 0
//    becomes (xi | xj) and (-xi | -xj) of weight w, an edge of weight w < 0
//    becomes (xi | -xj) and (-xi | xj) of weight -w. The cut value is then
//    the score minus cut_offset.
// Lines starting with "c" are comments, and a line starting with "%" ends the
// input. A clause may span several lines.
ReadResult read_instance(std::string_view text, InputFormat format);

// Reads a file, or standard input if path is "-". With Auto, a file name
// ending in ".cnf" selects CNF even without a header.
ReadResult read_instance_file(const std::string& path, InputFormat format);

}  // namespace accusolver
