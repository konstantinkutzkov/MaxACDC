#include "options.hpp"
#include "testing.hpp"

using msolver::parse_options;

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
