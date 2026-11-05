#include "reader.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <optional>
#include <sstream>
#include <vector>

namespace accusolver {
namespace {

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f'; }

// Splits text into lines and counts them.
class LineReader {
public:
    explicit LineReader(std::string_view text) : text_(text) {}

    // Returns false at the end of the text.
    bool next(std::string_view& line) {
        if (pos_ >= text_.size()) return false;
        std::size_t end = text_.find('\n', pos_);
        if (end == std::string_view::npos) end = text_.size();
        line = text_.substr(pos_, end - pos_);
        pos_ = end + 1;
        ++line_no_;
        return true;
    }

    std::size_t line_no() const { return line_no_; }

private:
    std::string_view text_;
    std::size_t pos_ = 0;
    std::size_t line_no_ = 0;
};

// Splits a line into whitespace-separated tokens.
class Tokens {
public:
    explicit Tokens(std::string_view line) : line_(line) {}

    bool next(std::string_view& token) {
        while (pos_ < line_.size() && is_space(line_[pos_])) ++pos_;
        if (pos_ >= line_.size()) return false;
        const std::size_t begin = pos_;
        while (pos_ < line_.size() && !is_space(line_[pos_])) ++pos_;
        token = line_.substr(begin, pos_ - begin);
        return true;
    }

private:
    std::string_view line_;
    std::size_t pos_ = 0;
};

std::string_view first_token(std::string_view line) {
    std::string_view token;
    Tokens tokens(line);
    return tokens.next(token) ? token : std::string_view{};
}

bool is_comment_or_blank(std::string_view line) {
    const std::string_view token = first_token(line);
    return token.empty() || token[0] == 'c';
}

std::optional<std::int64_t> parse_int(std::string_view token) {
    std::int64_t value = 0;
    const char* last = token.data() + token.size();
    const auto [ptr, ec] = std::from_chars(token.data(), last, value);
    if (ec != std::errc() || ptr != last) return std::nullopt;
    return value;
}

// An integer, or a decimal number with a zero fractional part such as "3.0".
std::optional<std::int64_t> parse_integral(std::string_view token) {
    const std::size_t dot = token.find('.');
    if (dot == std::string_view::npos) return parse_int(token);
    for (char c : token.substr(dot + 1)) {
        if (c != '0') return std::nullopt;
    }
    return parse_int(token.substr(0, dot));
}

bool checked_add(Weight& sum, Weight w) { return !__builtin_add_overflow(sum, w, &sum); }

std::string at_line(std::size_t line_no, const std::string& message) {
    return "line " + std::to_string(line_no) + ": " + message;
}

const std::string kWeightTooLarge = "the total soft weight exceeds 2^63 - 1";

// Reads WCNF in both formats, or CNF.
ReadResult read_clauses(std::string_view text, InputFormat format) {
    ReadResult result;
    Instance& inst = result.instance;
    LineReader lines(text);
    std::string_view line;

    bool header_seen = false;
    bool cnf = (format == InputFormat::Cnf);
    bool old_format = false;
    std::optional<Weight> top;
    std::int64_t declared_vars = 0;
    // Every variable in the file counts, also one that occurs only in a
    // dropped clause, so that the "v" line assigns all of them.
    std::int64_t max_var_seen = 0;
    Weight soft_total = 0;

    bool in_clause = false;
    bool clause_hard = false;
    Weight clause_weight = 0;
    bool any_clause = false;
    std::vector<Lit> clause;

    auto fail = [&](const std::string& message) {
        result.error = at_line(lines.line_no(), message);
        return result;
    };

    while (lines.next(line)) {
        if (is_comment_or_blank(line)) continue;
        const std::string_view head = first_token(line);
        if (head[0] == '%') break;
        if (head == "p") {
            if (header_seen || any_clause || in_clause) return fail("unexpected p line");
            header_seen = true;
            Tokens tokens(line);
            std::string_view token;
            std::vector<std::string_view> fields;
            while (tokens.next(token)) fields.push_back(token);
            if (fields.size() >= 2 && fields[1] == "cnf") {
                if (format == InputFormat::Wcnf) return fail("expected WCNF, found a CNF header");
                if (fields.size() != 4) return fail("expected 'p cnf <vars> <clauses>'");
                cnf = true;
            } else if (fields.size() >= 2 && fields[1] == "wcnf") {
                if (format == InputFormat::Cnf) return fail("expected CNF, found a WCNF header");
                if (fields.size() != 4 && fields.size() != 5) {
                    return fail("expected 'p wcnf <vars> <clauses> [<top>]'");
                }
                old_format = true;
                if (fields.size() == 5) {
                    top = parse_int(fields[4]);
                    if (!top || *top < 1) return fail("invalid top weight");
                }
            } else {
                return fail("unknown p line");
            }
            const auto vars = parse_int(fields[2]);
            const auto clauses = parse_int(fields[3]);
            if (!vars || *vars < 0 || *vars > kMaxDimacsVar || !clauses || *clauses < 0) {
                return fail("invalid numbers in the p line");
            }
            declared_vars = *vars;
            continue;
        }

        Tokens tokens(line);
        std::string_view token;
        while (tokens.next(token)) {
            if (!in_clause) {
                in_clause = true;
                clause.clear();
                if (cnf) {
                    clause_hard = false;
                    clause_weight = 1;
                } else if (token == "h") {
                    if (old_format) return fail("an 'h' clause in a file with a p line");
                    clause_hard = true;
                    clause_weight = 0;
                    continue;
                } else {
                    const auto w = parse_int(token);
                    if (!w || *w < 0) return fail("expected a nonnegative weight or 'h', found '" + std::string(token) + "'");
                    clause_hard = top.has_value() && *w >= *top;
                    clause_weight = clause_hard ? 0 : *w;
                    if (!clause_hard && !checked_add(soft_total, clause_weight)) return fail(kWeightTooLarge);
                    continue;
                }
                if (cnf && !checked_add(soft_total, clause_weight)) return fail(kWeightTooLarge);
            }
            const auto d = parse_int(token);
            if (!d) return fail("expected a literal, found '" + std::string(token) + "'");
            if (*d == 0) {
                inst.add_clause(clause, clause_weight, clause_hard);
                in_clause = false;
                any_clause = true;
                continue;
            }
            if (*d > kMaxDimacsVar || *d < -kMaxDimacsVar) return fail("variable index too large");
            max_var_seen = std::max(max_var_seen, *d > 0 ? *d : -*d);
            clause.push_back(from_dimacs(*d));
        }
        if (inst.lits.size() > std::numeric_limits<std::uint32_t>::max() / 2) {
            return fail("too many literals");
        }
    }
    if (in_clause) return fail("the last clause is not terminated by 0");
    inst.num_vars = static_cast<std::uint32_t>(std::max(declared_vars, max_var_seen));
    return result;
}

// Reads a Max-Cut edge list and encodes it as weighted Max 2-SAT.
ReadResult read_maxcut(std::string_view text) {
    ReadResult result;
    Instance& inst = result.instance;
    inst.from_maxcut = true;
    LineReader lines(text);
    std::string_view line;

    auto fail = [&](const std::string& message) {
        result.error = at_line(lines.line_no(), message);
        return result;
    };

    std::int64_t n = -1;
    std::int64_t m = 0;
    std::int64_t edges = 0;
    Weight soft_total = 0;
    std::vector<Lit> clause;

    while (lines.next(line)) {
        if (is_comment_or_blank(line) || first_token(line)[0] == '#') continue;
        Tokens tokens(line);
        std::string_view token;
        std::vector<std::string_view> fields;
        while (tokens.next(token)) fields.push_back(token);
        if (n < 0) {
            const auto nv = fields.size() == 2 ? parse_int(fields[0]) : std::nullopt;
            const auto mv = fields.size() == 2 ? parse_int(fields[1]) : std::nullopt;
            if (!nv || *nv < 0 || *nv > kMaxDimacsVar || !mv || *mv < 0) {
                return fail("expected '<vertices> <edges>'");
            }
            n = *nv;
            m = *mv;
            continue;
        }
        if (fields.size() != 3) return fail("expected '<i> <j> <weight>'");
        const auto i = parse_int(fields[0]);
        const auto j = parse_int(fields[1]);
        const auto w = parse_integral(fields[2]);
        if (!i || !j || *i < 1 || *i > n || *j < 1 || *j > n) return fail("vertex out of range");
        if (!w) return fail("the weight must be an integer, found '" + std::string(fields[2]) + "'");
        if (*w == std::numeric_limits<std::int64_t>::min()) return fail(kWeightTooLarge);
        ++edges;
        // A self-loop is never cut, and an edge of weight 0 never counts.
        if (*i == *j || *w == 0) continue;
        const Weight a = *w > 0 ? *w : -*w;
        if (!checked_add(soft_total, a) || !checked_add(soft_total, a) ||
            !checked_add(inst.cut_offset, a) || (*w < 0 && !checked_add(inst.cut_offset, a))) {
            return fail(kWeightTooLarge);
        }
        const Var u = static_cast<Var>(*i - 1);
        const Var v = static_cast<Var>(*j - 1);
        const bool negative_edge = *w < 0;
        clause = {make_lit(u, false), make_lit(v, negative_edge)};
        inst.add_clause(clause, a, false);
        clause = {make_lit(u, true), make_lit(v, !negative_edge)};
        inst.add_clause(clause, a, false);
    }
    if (n < 0) return fail("empty input");
    if (edges != m) {
        result.error = "the header announces " + std::to_string(m) + " edges, found " + std::to_string(edges);
        return result;
    }
    inst.num_vars = static_cast<std::uint32_t>(n);
    return result;
}

bool ends_with(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

}  // namespace

ReadResult read_instance(std::string_view text, InputFormat format) {
    if (format == InputFormat::MaxCut) return read_maxcut(text);
    return read_clauses(text, format);
}

ReadResult read_instance_file(const std::string& path, InputFormat format) {
    std::string text;
    if (path == "-") {
        text.assign(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
    } else {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            ReadResult result;
            result.error = path + ": cannot open the file";
            return result;
        }
        std::ostringstream buffer;
        buffer << in.rdbuf();
        text = buffer.str();
    }
    if (format == InputFormat::Auto && ends_with(path, ".cnf")) format = InputFormat::Cnf;
    ReadResult result = read_instance(text, format);
    if (!result.error.empty()) result.error = path + ": " + result.error;
    return result;
}

}  // namespace accusolver
