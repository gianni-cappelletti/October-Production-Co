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

add_executable(octobass-core-tests
  CompressorTests.cpp
  CompressorAudioTests.cpp
  CrossoverTests.cpp
  GraphicEQTests.cpp
  NoiseGateTests.cpp
  BassProcessorTests.cpp
  BassProcessorAudioTests.cpp
  BassProcessorSmoothingTests.cpp
  NamProcessorTests.cpp
  NamChainTests.cpp
  NamSampleRateTests.cpp
  BassProcessorLatencyTests.cpp
  ${CMAKE_SOURCE_DIR}/tests/support/AllocationTracker.cpp
)

target_link_libraries(octobass-core-tests
  PRIVATE
    octobass-core
    octob-nam
    gtest_main
)

target_compile_definitions(octobass-core-tests
  PRIVATE
    TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data"
)

target_include_directories(octobass-core-tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/tests/support
  SYSTEM PRIVATE
    ${CMAKE_SOURCE_DIR}/third_party
    ${CMAKE_SOURCE_DIR}/third_party/WDL/WDL
)

include(GoogleTest)
gtest_discover_tests(octobass-core-tests
    DISCOVERY_MODE PRE_TEST
    DISCOVERY_TIMEOUT 30
)
