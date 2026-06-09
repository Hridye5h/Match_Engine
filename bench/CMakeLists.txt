# Benchmark executable. Built with the project's default Release flags, so the
# numbers reflect an optimized build (the engine is header-only, so it inlines
# fully into this translation unit).
add_executable(bench_engine bench_main.cpp)
target_link_libraries(bench_engine PRIVATE matchengine me_project_options)

# Two-thread feed -> match pipeline over the lock-free SPSC ring.
add_executable(feed_pipeline feed_pipeline.cpp)
target_link_libraries(feed_pipeline PRIVATE matchengine me_project_options Threads::Threads)

# Tiny strategy backtester over a replayed market.
add_executable(backtest_demo backtest_demo.cpp)
target_link_libraries(backtest_demo PRIVATE matchengine me_project_options)
