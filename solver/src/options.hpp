#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "reader.hpp"
#include "search.hpp"

namespace accusolver {

// Command-line options. Every solver feature gets a switch here, and the
// defaults give the plain baseline.
struct Options {
    bool help = false;
    bool version = false;
    bool parse_only = false;
    InputFormat format = InputFormat::Auto;
    // Local search for the first incumbent (T07).
    bool ls = false;
    int ls_restarts = 20;
    std::uint64_t ls_seed = 1;
    // Root preprocessing (T08), and the UB, value order, pruning constraints,
    // their propagation and the sum check (T08, T12, T13, T14).
    bool preprocess = true;
    SearchOptions search;
    // Stop the search after this many seconds of wall time from the start; 0
    // means no limit (T18).
    double time_limit = 0.0;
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

}  // namespace accusolver
