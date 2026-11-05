#pragma once

#include <cstdint>

namespace accusolver {

// Variables are numbered from 0. The literal of variable v is 2v when
// positive and 2v + 1 when negative, as in MiniSat, so literals can index
// arrays directly.
using Var = std::uint32_t;
using Lit = std::uint32_t;

inline constexpr Lit make_lit(Var v, bool negative) { return 2 * v + (negative ? 1u : 0u); }
inline constexpr Var var_of(Lit l) { return l >> 1; }
inline constexpr bool is_negative(Lit l) { return (l & 1u) != 0; }
inline constexpr Lit negate(Lit l) { return l ^ 1u; }

// No literal, for fields that may be empty.
inline constexpr Lit kNoLit = ~Lit{0};

// The largest DIMACS variable index; larger ones would overflow a Lit.
inline constexpr std::int64_t kMaxDimacsVar = (std::int64_t{1} << 31) - 1;

// DIMACS literals are nonzero integers: d > 0 is variable d - 1 and d < 0 is
// the negation of variable -d - 1.
inline constexpr Lit from_dimacs(std::int64_t d) {
    return d > 0 ? make_lit(static_cast<Var>(d - 1), false)
                 : make_lit(static_cast<Var>(-d - 1), true);
}

inline constexpr std::int64_t to_dimacs(Lit l) {
    const std::int64_t v = std::int64_t{var_of(l)} + 1;
    return is_negative(l) ? -v : v;
}

}  // namespace accusolver
