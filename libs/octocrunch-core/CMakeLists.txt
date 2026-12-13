cmake_minimum_required(VERSION 3.15)
project(octocrunch-core VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(octocrunch-core STATIC src/CrunchProcessor.cpp)

target_include_directories(octocrunch-core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(octocrunch-core PRIVATE octob-nam)

if(APPLE)
    target_compile_options(octocrunch-core PRIVATE -Wall -Wextra)
elseif(WIN32)
    target_compile_definitions(octocrunch-core PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
endif()

set_target_properties(octocrunch-core PROPERTIES
    PUBLIC_HEADER "include/octocrunch-core/CrunchProcessor.hpp"
    POSITION_INDEPENDENT_CODE ON
)

if(BUILD_OCTOCRUNCH_CORE_TESTS OR BUILD_OCTOCRUNCH_JUCE_TESTS)
    add_subdirectory(tests/support)
endif()
if(BUILD_OCTOCRUNCH_CORE_TESTS)
    add_subdirectory(tests)
endif()
