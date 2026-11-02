#include "testing.hpp"

int main() {
    for (const mtest::TestCase& test : mtest::registry()) {
        const int before = mtest::failures();
        test.fn();
        std::cout << (mtest::failures() == before ? "ok   " : "FAIL ") << test.name
                  << "\n";
    }
    std::cout << mtest::registry().size() << " tests, " << mtest::failures()
              << " failed checks\n";
    return mtest::failures() == 0 ? 0 : 1;
}
