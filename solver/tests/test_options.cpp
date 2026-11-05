#include "options.hpp"
#include "testing.hpp"

using accusolver::parse_options;

TEST(parses_help_and_version) {
    const auto result = parse_options({"--help", "--version"});
    CHECK(result.error.empty());
    CHECK(result.options.help);
    CHECK(result.options.version);
}

TEST(parses_short_help) {
    const auto result = parse_options({"-h"});
    CHECK(result.error.empty());
    CHECK(result.options.help);
}

TEST(parses_input_file) {
    const auto result = parse_options({"instance.wcnf"});
    CHECK(result.error.empty());
    CHECK(result.options.input == "instance.wcnf");
    CHECK(!result.options.help);
}

TEST(empty_command_line_has_no_input) {
    const auto result = parse_options({});
    CHECK(result.error.empty());
    CHECK(result.options.input.empty());
}

TEST(rejects_unknown_option) {
    const auto result = parse_options({"--no-such-option"});
    CHECK(!result.error.empty());
}

TEST(rejects_second_input_file) {
    const auto result = parse_options({"a.wcnf", "b.wcnf"});
    CHECK(!result.error.empty());
}

TEST(parses_format_and_parse_only) {
    const auto result = parse_options({"--format=maxcut", "--parse-only", "g.mc"});
    CHECK(result.error.empty());
    CHECK(result.options.format == accusolver::InputFormat::MaxCut);
    CHECK(result.options.parse_only);
    CHECK(result.options.input == "g.mc");
}

TEST(rejects_unknown_format) {
    const auto result = parse_options({"--format=xml"});
    CHECK(!result.error.empty());
}

TEST(parses_time_limit) {
    const auto result = parse_options({"--time-limit=2.5", "a.wcnf"});
    CHECK(result.error.empty());
    CHECK(result.options.time_limit == 2.5);
    CHECK(parse_options({"a.wcnf"}).options.time_limit == 0.0);
    for (const char* bad : {"--time-limit=0", "--time-limit=-1", "--time-limit=", "--time-limit=1s",
                            "--time-limit=inf"}) {
        CHECK(!parse_options({bad}).error.empty());
    }
}

TEST(accepts_dash_for_standard_input) {
    const auto result = parse_options({"-"});
    CHECK(result.error.empty());
    CHECK(result.options.input == "-");
}
