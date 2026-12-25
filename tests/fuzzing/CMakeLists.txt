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

# fuzztest hard-codes `set(CMAKE_CXX_STANDARD 17)`. Abseil's ABI depends on the
# language standard (e.g. absl::SourceLocation is std::source_location from C++20 on),
# so a C++17 abseil does not link against C++23 code that uses it ("undefined reference
# to ...MakeErrorImpl<3>(string_view, std::source_location)"). Re-target every
# third-party target to the standard of the code that links against it.
function(ktailctl_set_cxx_standard_recursive dir standard)
  get_property(targets DIRECTORY ${dir} PROPERTY BUILDSYSTEM_TARGETS)
  foreach(target IN LISTS targets)
    get_target_property(type ${target} TYPE)
    if(NOT type STREQUAL "INTERFACE_LIBRARY")
      set_target_properties(${target} PROPERTIES CXX_STANDARD ${standard})
    endif()
  endforeach()
  get_property(subdirs DIRECTORY ${dir} PROPERTY SUBDIRECTORIES)
  foreach(subdir IN LISTS subdirs)
    ktailctl_set_cxx_standard_recursive(${subdir} ${standard})
  endforeach()
endfunction()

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
  ktailctl_set_cxx_standard_recursive(${CMAKE_CURRENT_SOURCE_DIR}/fuzztest ${CMAKE_CXX_STANDARD})
endblock()

# Instruments everything below with coverage + ASan when configured with
# -DFUZZTEST_FUZZING_MODE=ON (needed for `--fuzz=...`); no-op otherwise.
fuzztest_setup_fuzzing_flags()

# Status snapshot pipeline: Status::refresh() -> JSON -> PeerStatus & models.
# The Go side is replaced by the stub that the QtTest status tests use as well.
set(KTAILCTL_STATUS_SRC ${CMAKE_SOURCE_DIR}/src/tailscale/status)
add_ktailctl_test(fuzz_status
    SOURCES
        fuzz_status.cpp
        ${CMAKE_SOURCE_DIR}/tests/tailscale/status/test_status_wrapper_stub.cpp
        ${KTAILCTL_STATUS_SRC}/status.cpp
        ${KTAILCTL_STATUS_SRC}/peer_status.cpp
        ${KTAILCTL_STATUS_SRC}/location.cpp
        ${KTAILCTL_STATUS_SRC}/exit_node_status.cpp
        ${KTAILCTL_STATUS_SRC}/tailnet_status.cpp
        ${KTAILCTL_STATUS_SRC}/user_profile.cpp
        ${KTAILCTL_STATUS_SRC}/client_version.cpp
        ${KTAILCTL_STATUS_SRC}/mullvad_exit_node_model.cpp
        ${KTAILCTL_STATUS_SRC}/self_hosted_exit_node_model.cpp
        ${CMAKE_BINARY_DIR}/src/tailscale/status/logging_tailscale_status.cpp
        ${CMAKE_BINARY_DIR}/src/tailscale/preferences/logging_tailscale_preferences.cpp)
link_fuzztest(fuzz_status)
# fuzztest's domain templates (VectorOf, seeds, ...) call absl::Status helpers
# from header code, but its CMake targets do not declare the dependency.
target_link_libraries(fuzz_status PRIVATE absl::status)
