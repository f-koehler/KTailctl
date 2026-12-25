# fuzztest pulls in abseil, re2, antlr and googletest via FetchContent. That
# third-party code must not inherit the KDE build defaults that
# KDECMakeSettings applies to the whole project:
#
#  - CMAKE_INCLUDE_CURRENT_DIR(_IN_INTERFACE) adds every target's own source
#    dir to its include path, and CMAKE_INCLUDE_DIRECTORIES_PROJECT_BEFORE puts
#    project dirs ahead of the system ones. For abseil that means
#    `-I<abseil>/absl/time`, so libc's `#include <time.h>` resolves to
#    absl/time/time.h and <ctime>, <pthread.h>, ... fail to compile.
#  - CMAKE_AUTOMOC/AUTORCC create pointless *_autogen targets for every dep.
#  - BUILD_SHARED_LIBS=TRUE together with -Wl,--no-undefined makes abseil's
#    mutually dependent shared libs fail to link. Build the deps statically.
#  - KDECompilerSettings adds -Werror=undef etc., which vendored code violates
#    (see the block below).
#  - KDECompilerSettings adds -fno-exceptions, but e.g. antlr4's runtime
#    `throw`s. kde_enable_exceptions() only touches this directory's
#    CMAKE_CXX_FLAGS (and so the fuzztest subdirectory and fuzz targets, which
#    thereby share one exception setting with their dependencies).
kde_enable_exceptions()

block(SCOPE_FOR VARIABLES)
  set(BUILD_SHARED_LIBS OFF)
  set(CMAKE_INCLUDE_CURRENT_DIR OFF)
  set(CMAKE_INCLUDE_CURRENT_DIR_IN_INTERFACE OFF)
  set(CMAKE_INCLUDE_DIRECTORIES_PROJECT_BEFORE OFF)
  set(CMAKE_AUTOMOC OFF)
  set(CMAKE_AUTORCC OFF)
  # KDE's -Werror=undef/-Werror=return-type/... are policy for our own code.
  # Vendored code (antlr does `#if SOME_UNDEFINED_MACRO`) is not ours to fix,
  # so drop the -Werror=* flags and its warnings. Clang still honours
  # -Werror=<x> after -w, hence both steps.
  string(REGEX REPLACE " -Werror=[^ ]+" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
  string(APPEND CMAKE_CXX_FLAGS " -w")
  add_subdirectory(fuzztest SYSTEM)
endblock()

add_executable(fuzz_example fuzz_example.cpp)
link_fuzztest(fuzz_example)
