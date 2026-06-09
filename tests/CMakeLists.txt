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

# One test executable for the whole suite. Add new test_*.cpp files here as the
# engine grows (matching tests arrive with the matcher next).
add_executable(unit_tests
  test_pricelevel.cpp
  test_matching.cpp
  test_orderbook.cpp
  test_cancel.cpp
  test_market.cpp
  test_modify.cpp
  test_depth.cpp
  test_ioc_fok.cpp
  test_trade_buffer.cpp
  test_spsc_ring.cpp
  test_protocol.cpp
  test_backtest.cpp
)
target_link_libraries(unit_tests
  PRIVATE
    matchengine          # the engine under test (its public headers)
    me_project_options   # our shared warning flags
    GTest::gtest_main    # GoogleTest + a default main()
    Threads::Threads     # for the multi-threaded SPSC ring test
)

# Register each TEST() with CTest so `ctest` runs and reports them individually.
include(GoogleTest)
gtest_discover_tests(unit_tests)
