#pragma once

// Invariant checks. They are compiled into the Debug build only, where
// CMake defines MSOLVER_CHECK_INVARIANTS, and cost nothing in Release.

#include <cstdio>
#include <cstdlib>

namespace msolver {

#ifdef MSOLVER_CHECK_INVARIANTS
inline constexpr bool kInvariantChecks = true;
#else
inline constexpr bool kInvariantChecks = false;
#endif

}  // namespace msolver

#ifdef MSOLVER_CHECK_INVARIANTS
#define MSOLVER_CHECK(cond)                                                  \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "%s:%d: invariant failed: %s\n", __FILE__,  \
                         __LINE__, #cond);                                   \
            std::abort();                                                    \
        }                                                                    \
    } while (0)
#else
#define MSOLVER_CHECK(cond) ((void)0)
#endif
