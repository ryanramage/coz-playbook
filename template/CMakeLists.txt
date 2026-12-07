cmake_minimum_required(VERSION 3.25)

# Standalone build of the benchmark template. Build outside the module's
# repository: the Makefile generator writes files ending in .ts that a JS
# linter will pick up.
#
#   cmake -S bench -B /tmp/<module>-bench -DCMAKE_BUILD_TYPE=RelWithDebInfo
#   cmake --build /tmp/<module>-bench
#
# Profile a RelWithDebInfo build: optimised like Release, but with the debug
# information coz needs to map samples to lines. A Release build profiles as
# "Debug information was not found for any in-scope executables".

project(module_bench C)

add_executable(bench bench.c)

set_target_properties(
  bench
  PROPERTIES
  C_STANDARD 11
)

# Frame pointers, so that tools/offwake.sh (BPF) and perf can walk user
# stacks. Build the module's sources and libuv the same way.
if(NOT MSVC)
  target_compile_options(bench PRIVATE -fno-omit-frame-pointer)
endif()

# TODO: add the module's sources or link its static library target, e.g.
#   target_sources(bench PRIVATE ../src/module.c)
#   target_include_directories(bench PRIVATE ../include)

# Optional coz (https://github.com/plasma-umass/coz) progress points. Found in
# the usual prefixes or ~/.local; pass -DCOZ_INCLUDE_DIR to override.
find_path(COZ_INCLUDE_DIR coz.h HINTS $ENV{HOME}/.local/include)

if(COZ_INCLUDE_DIR)
  target_include_directories(bench PRIVATE ${COZ_INCLUDE_DIR})
  target_compile_definitions(bench PRIVATE HAVE_COZ)
  target_link_libraries(bench PRIVATE ${CMAKE_DL_LIBS})
endif()
