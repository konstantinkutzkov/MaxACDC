#include "options.hpp"

namespace msolver {

ParseResult parse_options(const std::vector<std::string>& args) {
    ParseResult result;
    Options& opt = result.options;
    const std::string format_prefix = "--format=";
    for (const std::string& arg : args) {
        if (arg == "-h" || arg == "--help") {
            opt.help = true;
        } else if (arg == "--version") {
            opt.version = true;
        } else if (arg == "--parse-only") {
            opt.parse_only = true;
        } else if (arg.starts_with(format_prefix)) {
            const std::string value = arg.substr(format_prefix.size());
            if (value == "auto") {
                opt.format = InputFormat::Auto;
            } else if (value == "wcnf") {
                opt.format = InputFormat::Wcnf;
            } else if (value == "cnf") {
                opt.format = InputFormat::Cnf;
            } else if (value == "maxcut") {
                opt.format = InputFormat::MaxCut;
            } else {
                result.error = "unknown format: " + value;
                return result;
            }
        } else if (arg.size() > 1 && arg[0] == '-') {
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
           "The instance is a file, or '-' for standard input.\n"
           "\n"
           "Options:\n"
           "  -h, --help        print this help and exit\n"
           "  --version         print the version and build type and exit\n"
           "  --format=FORMAT   auto (default: WCNF or CNF), wcnf, cnf, or maxcut\n"
           "                    (a Max-Cut edge list, never detected automatically)\n"
           "  --parse-only      read the instance, print its statistics and exit\n";
}

}  // namespace msolver
