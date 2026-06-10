cmake_minimum_required(VERSION 3.20)

project(MatchEngine
  VERSION 0.1.0
  DESCRIPTION "Price-time-priority limit-order-book matching engine"
  LANGUAGES CXX)

# --- Language standard -------------------------------------------------------
# C++20, required (no silent fallback), no compiler extensions (-std=c++20,
# not -std=gnu++20) so the code stays portable across GCC/Clang/MSVC.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# This is a performance project, so default to an optimized build when the
# user does not pick a build type (e.g. plain `cmake -S . -B build`).
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# On MinGW, link the GCC/C++ runtime statically so our binaries are
# self-contained (no libstdc++-6.dll / libgcc_s / libwinpthread DLL needed at
# runtime). This keeps the test + benchmark executables portable and avoids
# "DLL not found" surprises when ctest launches them.
if(MINGW)
  add_link_options(-static -static-libgcc -static-libstdc++)
endif()

# --- Shared compiler options as a reusable INTERFACE target ------------------
# First-party targets link this to inherit a consistent warning set + std.
add_library(me_project_options INTERFACE)
target_compile_features(me_project_options INTERFACE cxx_std_20)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(me_project_options INTERFACE -Wall -Wextra)
elseif(MSVC)
  target_compile_options(me_project_options INTERFACE /W4)
endif()

# --- The engine --------------------------------------------------------------
# Mostly header-only (the hot path inlines into callers), with the order-protocol
# parser as a compiled translation unit — so the engine is a STATIC library.
add_library(matchengine STATIC
  src/OrderProtocol.cpp
)
target_include_directories(matchengine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(matchengine PRIVATE me_project_options)

# --- Threads (for the SPSC feed pipeline and its test) -----------------------
find_package(Threads REQUIRED)

# --- Tests -------------------------------------------------------------------
enable_testing()
add_subdirectory(tests)

# --- Benchmarks --------------------------------------------------------------
add_subdirectory(bench)

# --- Tools (runnable CLI prototype) -------------------------------------------
add_subdirectory(tools)
