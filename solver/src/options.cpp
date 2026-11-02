#include "options.hpp"

namespace msolver {

ParseResult parse_options(const std::vector<std::string>& args) {
    ParseResult result;
    Options& opt = result.options;
    for (const std::string& arg : args) {
        if (arg == "-h" || arg == "--help") {
            opt.help = true;
        } else if (arg == "--version") {
            opt.version = true;
        } else if (!arg.empty() && arg[0] == '-') {
            result.error = "unknown option: " + arg;
            return result;
        } else if (opt.input.empty()) {
            opt.input = arg;
        } else {
            result.error = "more than one input file: " + arg;
            return result;
        }
    }
    return result;
}

std::string usage_text() {
    return "Usage: msolver [options] <instance>\n"
           "\n"
           "Exact solver for weighted partial Max-SAT with pruning constraints.\n"
           "\n"
           "Options:\n"
           "  -h, --help   print this help and exit\n"
           "  --version    print the version and build type and exit\n";
}

}  // namespace msolver
