#pragma once

#include <string>
#include <vector>

#include "reader.hpp"

namespace msolver {

// Command-line options. Every solver feature gets a switch here, and the
// defaults give the plain baseline.
struct Options {
    bool help = false;
    bool version = false;
    bool parse_only = false;
    InputFormat format = InputFormat::Auto;
    std::string input;  // instance file, "-" for standard input; empty if none
};

// The parsed options, or an error message if the command line is invalid.
struct ParseResult {
    Options options;
    std::string error;  // empty on success
};

// Parses the arguments after the program name.
ParseResult parse_options(const std::vector<std::string>& args);

std::string usage_text();

}  // namespace msolver
