cmake_minimum_required(VERSION 3.22)

include(FetchContent)

FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.14.0
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

enable_testing()

add_executable(octocrunch-plugin-tests
    TestMain.cpp
    PluginProcessorTests.cpp
    EditorTests.cpp
    ../Source/CrunchKnob.cpp
    ../Source/PluginProcessor.cpp
    ../Source/PluginEditor.cpp
)

target_include_directories(octocrunch-plugin-tests
    PRIVATE
        ../Source
)

target_compile_definitions(octocrunch-plugin-tests
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JucePlugin_Name="OctoCrunch"
        JucePlugin_VersionString="${PROJECT_VERSION}"
)

target_link_libraries(octocrunch-plugin-tests
    PRIVATE
        octocrunch-test-support
        OctoCrunch_Model
        juce-ui-shared
        October_SharedResources
        juce::juce_audio_utils
        GTest::gtest
)

include(GoogleTest)
gtest_discover_tests(octocrunch-plugin-tests
    DISCOVERY_MODE PRE_TEST
    DISCOVERY_TIMEOUT 30
)
