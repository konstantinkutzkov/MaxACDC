#include <chrono>
#include <iostream>
#include <string>
#include <vector>

#include "check.hpp"
#include "git_commit.hpp"
#include "instance.hpp"
#include "json.hpp"
#include "local_search.hpp"
#include "options.hpp"
#include "output.hpp"
#include "preprocess.hpp"
#include "reader.hpp"
#include "search.hpp"
#include "version.hpp"

namespace {

using Clock = std::chrono::steady_clock;

double seconds_since(Clock::time_point start) {
    return std::chrono::duration<double>(Clock::now() - start).count();
}

void print_statistics(std::ostream& out, const accusolver::Instance& inst) {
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

const char* status_name(accusolver::Status status) {
    switch (status) {
        case accusolver::Status::Optimum: return "OPTIMUM FOUND";
        case accusolver::Status::Unsatisfiable: return "UNSATISFIABLE";
        case accusolver::Status::Unknown: return "UNKNOWN";
    }
    return "UNKNOWN";
}

std::string build_description() {
    std::string s = std::string(accusolver::kBuildType) + ", commit " + accusolver::kGitCommit;
    if (accusolver::kInvariantChecks) s += ", invariant checks on";
    return s;
}

}  // namespace

int main(int argc, char** argv) {
    const auto program_start = Clock::now();
    const std::vector<std::string> args(argv + 1, argv + argc);
    const accusolver::ParseResult parsed = accusolver::parse_options(args);
    if (!parsed.error.empty()) {
        std::cerr << "accusolver: " << parsed.error << "\n"
                  << "Try 'accusolver --help'.\n";
        return 2;
    }
    const accusolver::Options& opt = parsed.options;
    if (opt.help) {
        std::cout << accusolver::usage_text();
        return 0;
    }
    if (opt.version) {
        std::cout << "AccuSolver " << accusolver::kVersion << " (" << build_description() << ")\n";
        return 0;
    }
    if (opt.input.empty()) {
        std::cerr << accusolver::usage_text();
        return 2;
    }

    const accusolver::ReadResult read = accusolver::read_instance_file(opt.input, opt.format);
    if (!read.error.empty()) {
        std::cerr << "accusolver: " << read.error << "\n";
        return 1;
    }
    const accusolver::Instance& inst = read.instance;
    std::cout << "c AccuSolver " << accusolver::kVersion << " (" << build_description() << ")\n";
    print_statistics(std::cout, inst);
    if (opt.parse_only) return 0;

    // The run's statistics, printed at the end as one JSON line.
    accusolver::JsonObject json;
    std::string options;
    for (const std::string& arg : args) {
        if (arg == opt.input) continue;
        if (!options.empty()) options += " ";
        options += arg;
    }
    json.add_string("solver", "AccuSolver")
        .add_string("version", accusolver::kVersion)
        .add_string("commit", accusolver::kGitCommit)
        .add_string("build", accusolver::kBuildType)
        .add_string("instance", opt.input)
        .add_string("options", options)
        .add_uint("vars", inst.num_vars)
        .add_uint("clauses", inst.num_clauses())
        .add_uint("hard", inst.num_hard());

    const auto start = Clock::now();
    // The search works on the preprocessed instance, which gives every
    // assignment the same score and cost; the output uses the input instance.
    accusolver::Instance work;
    if (opt.preprocess) {
        accusolver::PreprocessStats stats;
        const auto pre_start = Clock::now();
        work = accusolver::preprocess(inst, &stats);
        json.add_real("time_preprocess", seconds_since(pre_start))
            .add_uint("pre_merged", stats.merged)
            .add_uint("pre_resolved", stats.resolved)
            .add_uint("pre_clauses", work.num_clauses());
        std::cout << "c preprocess: " << stats.merged << " soft clauses merged, " << stats.resolved
                  << " resolutions, " << work.num_clauses() << " clauses left\n";
    } else {
        work = inst;
    }
    accusolver::Search search(work, opt.search);
    if (opt.time_limit > 0) {
        search.set_deadline(program_start + std::chrono::duration_cast<Clock::duration>(
                                                std::chrono::duration<double>(opt.time_limit)));
    }
    accusolver::LocalSearchResult ls;
    if (opt.ls) {
        const auto ls_start = Clock::now();
        ls = accusolver::local_search(work, opt.ls_restarts, opt.ls_seed);
        const double ls_time = seconds_since(ls_start);
        json.add_real("time_ls", ls_time).add_bool("ls_found", ls.found).add_uint("ls_flips", ls.flips);
        if (ls.found) {
            json.add_int("ls_score", ls.score);
            accusolver::write_cost_line(std::cout, inst.total_soft_weight() - ls.score);
            search.set_incumbent(ls.assignment, ls.score);
            std::cout << "c ls score " << ls.score;
        } else {
            std::cout << "c ls found no assignment that satisfies the hard clauses";
        }
        std::cout << " (" << opt.ls_restarts << " restarts, " << ls.flips << " flips, " << ls_time
                  << " s)\n";
        std::cout.flush();
    }
    const auto search_start = Clock::now();
    const accusolver::SearchResult result = search.run([](accusolver::Weight cost) {
        accusolver::write_cost_line(std::cout, cost);
        std::cout.flush();
    });
    const double search_time = seconds_since(search_start);
    const double elapsed = seconds_since(start);
    const accusolver::SearchStats& st = result.stats;
    // The search returns Unknown only when it stops at the time limit.
    const bool stopped = result.status == accusolver::Status::Unknown;

    if (stopped) std::cout << "c time limit reached, progress " << st.progress << "\n";
    std::cout << "c nodes " << st.nodes << "\n";
    if (opt.search.ub >= accusolver::UbMode::Subsets) {
        std::cout << "c inconsistent subsets " << st.subsets << "\n";
    }
    if (opt.search.prune) {
        std::cout << "c pruning constraints " << st.constraints << " (not added: " << st.skipped_hard
                  << " for hard clauses, " << st.skipped_satisfied << " never violated), "
                  << st.prunes_constraint << " prunes";
        if (opt.search.sum_check) std::cout << ", " << st.prunes_sum << " by the sum check";
        if (opt.search.propagate) std::cout << ", " << st.forced_constraint << " forced literals";
        std::cout << "\n";
    }
    std::cout << "c time " << elapsed << " s\n";
    if (opt.ls && ls.found && result.status == accusolver::Status::Optimum) {
        std::cout << "c ls gap " << result.score - ls.score << " (optimum " << result.score
                  << ", local search " << ls.score << ")\n";
    }

    json.add_string("status", status_name(result.status)).add_bool("time_limit_reached", stopped);
    // The optimum, or the best assignment found before the time limit.
    if (result.status == accusolver::Status::Optimum || (stopped && result.score >= 0)) {
        json.add_int("score", result.score).add_int("cost", inst.total_soft_weight() - result.score);
        if (inst.from_maxcut) json.add_int("cut", result.score - inst.cut_offset);
    }
    json.add_real("time", elapsed)
        .add_real("time_search", search_time)
        .add_real("time_ub", st.time_ub)
        .add_real("time_propagate", st.time_propagate)
        .add_uint("nodes", st.nodes)
        .add_uint("internal", st.internal)
        .add_uint("prunes_hard", st.prunes_hard)
        .add_uint("prunes_constraint", st.prunes_constraint)
        .add_uint("prunes_sum", st.prunes_sum)
        .add_uint("prunes_ub", st.prunes_ub)
        .add_uint("prunes_subsets", st.prunes_subsets)
        .add_uint("improvements", st.improvements)
        .add_uint("forced", st.forced)
        .add_uint("forced_constraint", st.forced_constraint)
        .add_uint("subsets", st.subsets)
        .add_uint("max_depth", st.max_depth)
        .add_uint("constraints", st.constraints)
        .add_uint("skipped_hard", st.skipped_hard)
        .add_uint("skipped_satisfied", st.skipped_satisfied)
        .add_real("progress", st.progress);
    std::cout << "c stats " << json.str() << "\n";

    accusolver::write_result(std::cout, inst, result.status,
                          result.status == accusolver::Status::Optimum ? &result.assignment : nullptr);
    return 0;
}
