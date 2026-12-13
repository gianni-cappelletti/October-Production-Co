cmake_minimum_required(VERSION 3.15)
project(octob-nam VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(NAM_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/NeuralAmpModelerCore)

set(NAM_SOURCES
    ${NAM_DIR}/NAM/activations.cpp
    ${NAM_DIR}/NAM/container.cpp
    ${NAM_DIR}/NAM/conv1d.cpp
    ${NAM_DIR}/NAM/convnet.cpp
    ${NAM_DIR}/NAM/dsp.cpp
    ${NAM_DIR}/NAM/get_dsp.cpp
    ${NAM_DIR}/NAM/linear.cpp
    ${NAM_DIR}/NAM/lstm.cpp
    ${NAM_DIR}/NAM/ring_buffer.cpp
    ${NAM_DIR}/NAM/util.cpp
    ${NAM_DIR}/NAM/wavenet/a2_fast.cpp
    ${NAM_DIR}/NAM/wavenet/model.cpp
    ${NAM_DIR}/NAM/wavenet/slimmable.cpp
)

add_library(octob-nam STATIC src/ModelRateBridge.cpp src/NamModelLoader.cpp ${NAM_SOURCES})

target_include_directories(octob-nam
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

# NAM and its dependencies (Eigen, nlohmann) as SYSTEM to suppress warnings
target_include_directories(octob-nam SYSTEM
    PUBLIC
        ${NAM_DIR}
        ${NAM_DIR}/Dependencies/eigen
        ${NAM_DIR}/Dependencies/nlohmann
)

# AudioDSPTools' resampler is an implementation detail of ModelRateBridge
target_include_directories(octob-nam SYSTEM
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/AudioDSPTools
        ${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/AudioDSPTools/dsp/ResamplingContainer/Dependencies
)

# Every translation unit that includes NAM headers must agree on the sample type
target_compile_definitions(octob-nam
    PUBLIC
        NAM_SAMPLE_FLOAT
        NAM_USE_INLINE_GEMM
)

option(OCTOBASS_NAM_A2_FAST "Use the NAM core specialised path for A2-shaped WaveNet models" OFF)
if(OCTOBASS_NAM_A2_FAST)
    target_compile_definitions(octob-nam PRIVATE NAM_ENABLE_A2_FAST)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    # Optimised in Debug as well: unoptimised Eigen makes NAM far slower than real time,
    # which stalls every debug session and test run that renders audio
    set_source_files_properties(${NAM_SOURCES}
        PROPERTIES
        COMPILE_FLAGS "-Wno-unused-parameter -Wno-error -ffast-math"
        COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>"
    )
endif()

# glibc's <sys/sysmacros.h> defines major()/minor() macros that collide with NAM's version parsing
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_options(octob-nam PUBLIC
        "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/src/UndefineGlibcDeviceMacros.h")
endif()

if(APPLE)
    target_compile_options(octob-nam PRIVATE -Wall -Wextra)
elseif(WIN32)
    target_compile_definitions(octob-nam
        PUBLIC
            __restrict__=__restrict
        PRIVATE
            _CRT_SECURE_NO_WARNINGS
            NOMINMAX
    )
endif()

set_target_properties(octob-nam PROPERTIES
    PUBLIC_HEADER "include/octob-nam/ModelRateBridge.hpp;include/octob-nam/NamModelLoader.hpp"
    POSITION_INDEPENDENT_CODE ON
)
