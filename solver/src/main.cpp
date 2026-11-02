#include <chrono>
#include <iostream>
#include <string>
#include <vector>

#include "check.hpp"
#include "instance.hpp"
#include "local_search.hpp"
#include "options.hpp"
#include "output.hpp"
#include "preprocess.hpp"
#include "reader.hpp"
#include "search.hpp"
#include "version.hpp"

namespace {

void print_statistics(std::ostream& out, const msolver::Instance& inst) {
    const std::size_t hard = inst.num_hard();
    out << "c instance: " << inst.num_vars << " variables, " << inst.num_clauses()
        << " clauses (" << hard << " hard, " << inst.num_clauses() - hard
        << " soft), soft weight " << inst.total_soft_weight() << "\n";
    if (inst.satisfied_constant != 0 || inst.falsified_constant != 0) {
        out << "c constants: satisfied " << inst.satisfied_constant << ", falsified "
            << inst.falsified_constant << "\n";
    }
    if (inst.from_maxcut) {
        out << "c Max-Cut input: cut value = score - " << inst.cut_offset << "\n";
    }
}

}  // namespace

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

    const msolver::ReadResult read = msolver::read_instance_file(opt.input, opt.format);
    if (!read.error.empty()) {
        std::cerr << "msolver: " << read.error << "\n";
        return 1;
    }
    const msolver::Instance& inst = read.instance;
    std::cout << "c msolver " << msolver::kVersion << " (" << msolver::kBuildType << ")\n";
    print_statistics(std::cout, inst);
    if (opt.parse_only) return 0;

    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    // The search works on the preprocessed instance, which gives every
    // assignment the same score and cost; the output uses the input instance.
    msolver::Instance work;
    if (opt.preprocess) {
        msolver::PreprocessStats stats;
        work = msolver::preprocess(inst, &stats);
        std::cout << "c preprocess: " << stats.merged << " soft clauses merged, " << stats.resolved
                  << " resolutions, " << work.num_clauses() << " clauses left\n";
    } else {
        work = inst;
    }
    msolver::Search search(work, opt.search);
    msolver::LocalSearchResult ls;
    if (opt.ls) {
        ls = msolver::local_search(work, opt.ls_restarts, opt.ls_seed);
        const std::chrono::duration<double> ls_time = Clock::now() - start;
        if (ls.found) {
            msolver::write_cost_line(std::cout, inst.total_soft_weight() - ls.score);
            search.set_incumbent(ls.assignment, ls.score);
            std::cout << "c ls score " << ls.score;
        } else {
            std::cout << "c ls found no assignment that satisfies the hard clauses";
        }
        std::cout << " (" << opt.ls_restarts << " restarts, " << ls.flips << " flips, "
                  << ls_time.count() << " s)\n";
        std::cout.flush();
    }
    const msolver::SearchResult result = search.run([](msolver::Weight cost) {
        msolver::write_cost_line(std::cout, cost);
        std::cout.flush();
    });
    const std::chrono::duration<double> elapsed = Clock::now() - start;
    std::cout << "c nodes " << result.nodes << "\n";
    if (opt.search.ub >= msolver::UbMode::Subsets) {
        std::cout << "c inconsistent subsets " << result.subsets << "\n";
    }
    std::cout << "c time " << elapsed.count() << " s\n";
    if (opt.ls && ls.found && result.status == msolver::Status::Optimum) {
        std::cout << "c ls gap " << result.score - ls.score << " (optimum " << result.score
                  << ", local search " << ls.score << ")\n";
    }
    msolver::write_result(std::cout, inst, result.status,
                          result.status == msolver::Status::Optimum ? &result.assignment : nullptr);
    return 0;
}
