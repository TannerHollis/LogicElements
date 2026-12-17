# Builds the bench: a shared library that lets the Python scripts in this folder drive the real C runtime.
#
#   cmake -S docs/guide/examples -B build/guide
#   cmake --build build/guide --config Release --target guide_bench
cmake_minimum_required(VERSION 3.15)
project(LogicElementsGuide LANGUAGES C CXX)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../.. logicelements EXCLUDE_FROM_ALL)

add_library(guide_bench SHARED bench.c)
target_include_directories(guide_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../../src/runtime/include)
target_link_libraries(guide_bench PRIVATE LogicElements)
add_dependencies(guide_bench le_compiler le)

# Put the bench and the compiler side by side, whatever the generator.
set_target_properties(guide_bench le_compiler le PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY $<1:${CMAKE_BINARY_DIR}/tools>
    LIBRARY_OUTPUT_DIRECTORY $<1:${CMAKE_BINARY_DIR}/tools>)
