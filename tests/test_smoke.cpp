#include <gtest/gtest.h>

// Phase 0 smoke test.
//
// This asserts nothing about the matching engine (there is none yet). Its only
// job is to prove the full pipeline works end-to-end: CMake configures, g++
// compiles C++20, GoogleTest links, and `ctest` discovers and runs the test.
//
// In Phase 1 we replace this file with real matching-rule tests.
TEST(Smoke, ToolchainWorks) {
    EXPECT_EQ(2 + 2, 4);
}
