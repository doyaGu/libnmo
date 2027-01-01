# What a test of libnmo, the engine or the block packs is built with: the test
# framework, the helpers of this directory and the functions that register tests.

add_library(test_framework STATIC ../test_framework.c)
target_include_directories(test_framework PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/.." "${CMAKE_CURRENT_SOURCE_DIR}"
    "${PROJECT_SOURCE_DIR}/include")
target_compile_definitions(test_framework PUBLIC
    NMO_TEST_DATA_DIR="${PROJECT_SOURCE_DIR}/data"
    NMO_TEST_SCRATCH_DIR="${CMAKE_BINARY_DIR}/tests/scratch")
include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/NmoTests.cmake")
