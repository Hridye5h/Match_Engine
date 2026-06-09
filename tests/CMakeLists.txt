# GoogleTest is pulled in at configure time via FetchContent — no system
# install needed, and the exact version is pinned for reproducible builds.
include(FetchContent)
FetchContent_Declare(
  googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG        v1.15.2
  GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(googletest)

# One test executable for the whole suite. We add real matching-rule tests to
# this list in Phase 1; test_smoke.cpp just proves the toolchain is wired up.
add_executable(unit_tests
  test_smoke.cpp
)
target_link_libraries(unit_tests
  PRIVATE
    matchengine          # the engine under test (its public headers)
    me_project_options   # our shared warning flags
    GTest::gtest_main    # GoogleTest + a default main()
)

# Register each TEST() with CTest so `ctest` runs and reports them individually.
include(GoogleTest)
gtest_discover_tests(unit_tests)
