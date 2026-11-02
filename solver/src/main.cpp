#include <iostream>
#include <string>
#include <vector>

#include "check.hpp"
#include "options.hpp"
#include "version.hpp"

int main(int argc, char** argv) {
    const std::vector<std::string> args(argv + 1, argv + argc);
    const msolver::ParseResult parsed = msolver::parse_options(args);
    if (!parsed.error.empty()) {
        std::cerr << "msolver: " << parsed.error << "\n"
                  << "Try 'msolver --help'.\n";
        return 2;
    }
    const msolver::Options& opt = parsed.options;
    if (opt.help) {
        std::cout << msolver::usage_text();
        return 0;
    }
    if (opt.version) {
        std::cout << "msolver " << msolver::kVersion << " (" << msolver::kBuildType
                  << (msolver::kInvariantChecks ? ", invariant checks on" : "")
                  << ")\n";
        return 0;
    }
    if (opt.input.empty()) {
        std::cerr << msolver::usage_text();
        return 2;
    }
    std::cerr << "msolver: solving is not implemented yet\n";
    return 1;
}
