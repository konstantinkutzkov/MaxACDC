#pragma once

// A minimal unit-test framework, so that the tests need no external
// library. TEST(name) registers a test function. CHECK(cond) records a
// failure and lets the test continue. test_main.cpp runs every test.

#include <iostream>
#include <vector>

namespace mtest {

struct TestCase {
    const char* name;
    void (*fn)();
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> tests;
    return tests;
}

inline int& failures() {
    static int count = 0;
    return count;
}

struct Registrar {
    Registrar(const char* name, void (*fn)()) { registry().push_back({name, fn}); }
};

}  // namespace mtest

#define TEST(name)                                              \
    static void name();                                         \
    static const ::mtest::Registrar registrar_##name(#name, name); \
    static void name()

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            ++::mtest::failures();                                        \
            std::cerr << __FILE__ << ":" << __LINE__                      \
                      << ": CHECK failed: " #cond "\n";                   \
        }                                                                 \
    } while (0)
