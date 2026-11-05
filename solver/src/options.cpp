#include "options.hpp"

#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace accusolver {

namespace {

// The value of an option "--name=value" as a nonnegative integer.
bool parse_count(const std::string& value, std::uint64_t& out) {
    const char* last = value.data() + value.size();
    const auto [ptr, ec] = std::from_chars(value.data(), last, out);
    return ec == std::errc() && ptr == last && !value.empty();
}

// The value of an option "--name=value" as a positive number of seconds.
bool parse_seconds(const std::string& value, double& out) {
    char* end = nullptr;
    const double x = std::strtod(value.c_str(), &end);
    if (value.empty() || end != value.c_str() + value.size() || !(x > 0) || !std::isfinite(x)) return false;
    out = x;
    return true;
}

}  // namespace

ParseResult parse_options(const std::vector<std::string>& args) {
    ParseResult result;
    Options& opt = result.options;
    const std::string format_prefix = "--format=";
    const std::string restarts_prefix = "--ls-restarts=";
    const std::string seed_prefix = "--ls-seed=";
    const std::string ub_prefix = "--ub=";
    const std::string gate_prefix = "--ub-gate=";
    const std::string value_prefix = "--value=";
    const std::string limit_prefix = "--time-limit=";
    for (const std::string& arg : args) {
        if (arg == "-h" || arg == "--help") {
            opt.help = true;
        } else if (arg == "--version") {
            opt.version = true;
        } else if (arg == "--parse-only") {
            opt.parse_only = true;
        } else if (arg == "--ls") {
            opt.ls = true;
        } else if (arg.starts_with(restarts_prefix)) {
            std::uint64_t n = 0;
            if (!parse_count(arg.substr(restarts_prefix.size()), n) || n > 1000000) {
                result.error = "invalid number of restarts: " + arg;
                return result;
            }
            opt.ls_restarts = static_cast<int>(n);
        } else if (arg.starts_with(seed_prefix)) {
            if (!parse_count(arg.substr(seed_prefix.size()), opt.ls_seed)) {
                result.error = "invalid seed: " + arg;
                return result;
            }
        } else if (arg == "--no-preprocess") {
            opt.preprocess = false;
        } else if (arg.starts_with(ub_prefix)) {
            const std::string value = arg.substr(ub_prefix.size());
            if (value == "trivial") {
                opt.search.ub = UbMode::Trivial;
            } else if (value == "units") {
                opt.search.ub = UbMode::Units;
            } else if (value == "subsets") {
                opt.search.ub = UbMode::Subsets;
            } else if (value == "failed") {
                opt.search.ub = UbMode::Failed;
            } else {
                result.error = "unknown UB: " + value;
                return result;
            }
        } else if (arg.starts_with(gate_prefix)) {
            std::uint64_t gate = 0;
            if (!parse_count(arg.substr(gate_prefix.size()), gate) ||
                gate > static_cast<std::uint64_t>(INT64_MAX)) {
                result.error = "invalid gate: " + arg;
                return result;
            }
            opt.search.ub_gate = static_cast<Weight>(gate);
        } else if (arg.starts_with(value_prefix)) {
            const std::string value = arg.substr(value_prefix.size());
            if (value == "false") {
                opt.search.value = ValueOrder::False;
            } else if (value == "jw") {
                opt.search.value = ValueOrder::JeroslowWang;
            } else {
                result.error = "unknown value order: " + value;
                return result;
            }
        } else if (arg == "--prune") {
            opt.search.prune = true;
        } else if (arg == "--sum-check") {
            opt.search.sum_check = true;
        } else if (arg == "--propagate") {
            opt.search.propagate = true;
        } else if (arg.starts_with(limit_prefix)) {
            if (!parse_seconds(arg.substr(limit_prefix.size()), opt.time_limit)) {
                result.error = "invalid time limit: " + arg;
                return result;
            }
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
    return "Usage: accusolver [options] <instance>\n"
           "\n"
           "Exact solver for weighted partial Max-SAT with pruning constraints.\n"
           "The instance is a file, or '-' for standard input.\n"
           "\n"
           "Options:\n"
           "  -h, --help        print this help and exit\n"
           "  --version         print the version and build type and exit\n"
           "  --format=FORMAT   auto (default: WCNF or CNF), wcnf, cnf, or maxcut\n"
           "                    (a Max-Cut edge list, never detected automatically)\n"
           "  --parse-only      read the instance, print its statistics and exit\n"
           "\n"
           "Search:\n"
           "  --ls              start from the best of several one-flip local searches\n"
           "  --ls-restarts=N   number of local searches (default 20)\n"
           "  --ls-seed=S       seed of their random starting points (default 1)\n"
           "  --no-preprocess   skip the root preprocessing (Lemmas 2.1 and 2.2)\n"
           "  --ub=MODE         the UB: trivial, units (with unit cancellation), subsets\n"
           "                    (plus inconsistent subsets from simulated unit\n"
           "                    propagation), or failed (default: plus failed literals)\n"
           "  --ub-gate=W       look for subsets only if UB - LB <= W (default 0: always)\n"
           "  --value=ORDER     the value tried first, called preferred: false (default)\n"
           "                    or jw (the larger weighted Jeroslow-Wang score; ties: true)\n"
           "  --prune           add the pruning constraint C(v) on the branch of the\n"
           "                    nonpreferred value\n"
           "  --sum-check       with --prune: also prune when the sum of the constraints\n"
           "                    cannot be satisfied\n"
           "  --propagate       with --prune: assign the literals the constraints imply\n"
           "  --time-limit=S    stop after S seconds with status UNKNOWN, and report the\n"
           "                    statistics and the best cost found so far\n";
}

}  // namespace accusolver
