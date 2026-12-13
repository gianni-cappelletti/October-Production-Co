cmake_minimum_required(VERSION 3.22)

project(OctoCRUNCH VERSION ${OCTOCRUNCH_VERSION})

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Note: JUCE, juce-ui-shared and octocrunch-core are added by root CMakeLists.txt

set(FORMATS VST3 AU)

juce_add_binary_data(OctoCRUNCH_Model
    HEADER_NAME OctoCrunchModel.h
    NAMESPACE OctoCrunchModel
    SOURCES ../model/OctoCRUNCH.nam)
set_target_properties(OctoCRUNCH_Model PROPERTIES POSITION_INDEPENDENT_CODE ON)

juce_add_plugin(OctoCRUNCH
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
    PRODUCT_NAME "OctoCRUNCH")

target_sources(OctoCRUNCH PRIVATE
    Source/CrunchKnob.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

target_compile_definitions(OctoCRUNCH
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(OctoCRUNCH
    PRIVATE
        juce::juce_audio_utils
        octocrunch-core
        OctoCRUNCH_Model
        juce-ui-shared
        October_SharedResources
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

if(BUILD_OCTOCRUNCH_JUCE_TESTS)
    add_subdirectory(tests)
endif()
