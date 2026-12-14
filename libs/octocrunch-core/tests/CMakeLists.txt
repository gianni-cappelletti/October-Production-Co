cmake_minimum_required(VERSION 3.15)

include(FetchContent)

FetchContent_Declare(
  googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG v1.14.0
)

set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

enable_testing()

add_executable(octocrunch-core-tests
  CrunchProcessorTests.cpp
  ${CMAKE_SOURCE_DIR}/tests/support/AllocationTracker.cpp
)

target_link_libraries(octocrunch-core-tests
  PRIVATE
    octocrunch-test-support
    gtest_main
)

target_include_directories(octocrunch-core-tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/tests/support
)

include(GoogleTest)
gtest_discover_tests(octocrunch-core-tests
    DISCOVERY_MODE PRE_TEST
    DISCOVERY_TIMEOUT 30
)
