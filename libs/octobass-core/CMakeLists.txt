cmake_minimum_required(VERSION 3.15)
project(octobass-core VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(SOURCES
    src/BassProcessor.cpp
    src/BusCompressor.cpp
    src/Compressor.cpp
    src/Crossover.cpp
    src/FETCompressor.cpp
    src/GraphicEQ.cpp
    src/NamProcessor.cpp
    src/NoiseGate.cpp
    src/OptoCompressor.cpp
    src/VCACompressor.cpp
)

add_library(octobass-core STATIC ${SOURCES})

target_include_directories(octobass-core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(octobass-core
    PUBLIC
        octobir-core
    PRIVATE
        octob-nam
)

if(APPLE)
    target_compile_options(octobass-core PRIVATE -Wall -Wextra)
elseif(WIN32)
    target_compile_definitions(octobass-core PRIVATE
        _CRT_SECURE_NO_WARNINGS
        NOMINMAX
    )
endif()

set_target_properties(octobass-core PROPERTIES
    PUBLIC_HEADER "include/octobass-core/BassProcessor.hpp;include/octobass-core/BusCompressor.hpp;include/octobass-core/Compressor.hpp;include/octobass-core/CompressorMode.hpp;include/octobass-core/Crossover.hpp;include/octobass-core/FETCompressor.hpp;include/octobass-core/GraphicEQ.hpp;include/octobass-core/NamProcessor.hpp;include/octobass-core/NoiseGate.hpp;include/octobass-core/OptoCompressor.hpp;include/octobass-core/Types.hpp;include/octobass-core/VCACompressor.hpp"
    POSITION_INDEPENDENT_CODE ON
)

option(BUILD_OCTOBASS_CORE_TESTS "Build octobass-core unit tests" OFF)
if(BUILD_OCTOBASS_CORE_TESTS)
    add_subdirectory(tests)
endif()

option(BUILD_OCTOBASS_CORE_BENCH "Build the octobass-core real-time load benchmark" OFF)
if(BUILD_OCTOBASS_CORE_BENCH)
    add_subdirectory(bench)
endif()
