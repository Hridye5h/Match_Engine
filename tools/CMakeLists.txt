# Runnable prototype: replay an order script or drive the book interactively.
add_executable(match_cli match_cli.cpp)
target_link_libraries(match_cli PRIVATE matchengine me_project_options)
