cmake_minimum_required(VERSION 3.22)

project(OctoCrunch VERSION ${OCTOCRUNCH_VERSION})

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Note: JUCE, juce-ui-shared and octocrunch-core are added by root CMakeLists.txt

set(FORMATS VST3 AU)

juce_add_binary_data(OctoCrunch_Model
    HEADER_NAME OctoCrunchModel.h
    NAMESPACE OctoCrunchModel
    SOURCES ../model/OctoCrunch.nam)
set_target_properties(OctoCrunch_Model PROPERTIES POSITION_INDEPENDENT_CODE ON)

juce_add_plugin(OctoCrunch
    COMPANY_NAME "October Production Co."
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_MANUFACTURER_CODE Octb
    PLUGIN_CODE Ocrn
    FORMATS ${FORMATS}
    PRODUCT_NAME "OctoCrunch")

target_sources(OctoCrunch PRIVATE
    Source/CrunchKnob.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

target_compile_definitions(OctoCrunch
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(OctoCrunch
    PRIVATE
        juce::juce_audio_utils
        octocrunch-core
        OctoCrunch_Model
        juce-ui-shared
        October_SharedResources
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

if(BUILD_OCTOCRUNCH_JUCE_TESTS)
    add_subdirectory(tests)
endif()
