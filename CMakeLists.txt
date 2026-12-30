# Copyright (c) 2026 Omnico Audio. All rights reserved.
cmake_minimum_required(VERSION 3.22)

# The version names the plugin and its IDs (same scheme as Pullup and Nodal Selecta): each
# major.minor version is its own plugin ("Mobius Selecta 0.4") with its own plugin code and
# bundle ID, so versions install side by side. The patch number is for rebuilds.
set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
project(MobiusSelecta VERSION 0.4.0 LANGUAGES C CXX)

set(MS_VERSION_SHORT "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}")
set(MS_PRODUCT_NAME "Mobius Selecta ${MS_VERSION_SHORT}")
set(_ms_digits "0123456789abcdefghijklmnopqrstuvwxyz")
string(SUBSTRING "${_ms_digits}" ${PROJECT_VERSION_MAJOR} 1 _ms_major)
string(SUBSTRING "${_ms_digits}" ${PROJECT_VERSION_MINOR} 1 _ms_minor)
set(MS_PLUGIN_CODE "Mb${_ms_major}${_ms_minor}")
file(WRITE "${CMAKE_BINARY_DIR}/ms_version.txt" "${MS_VERSION_SHORT}")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(MS_BUILD_PLUGIN "Build the JUCE plugin (needs JUCE)" ON)
option(MS_BUILD_TESTS "Build the engine tests" ON)
set(MS_JUCE_DIR "" CACHE PATH "Path to a local JUCE checkout. Leave empty to download JUCE.")
set(MS_CLAP_DIR "" CACHE PATH "Path to a local clap-juce-extensions checkout. Leave empty to download it.")

# ---------------------------------------------------------------------------
# The engines every Selecta shares: an unmodified copy of selecta-core 0.1.0. Don't edit it here;
# change it in selecta-core and copy the new version over, so the products don't drift apart.
set(SELECTA_CLAP_DIR "${MS_CLAP_DIR}" CACHE PATH "" FORCE)
add_subdirectory(libs/selecta-core)

# Engine and kit: plain C++, no JUCE. Shared by the plugin and the tests.
add_library(ms_core STATIC Source/engine/MobiusEngine.cpp Source/engine/Performance.cpp Source/engine/Kit.cpp)
target_include_directories(ms_core PUBLIC Source/engine)
target_link_libraries(ms_core PUBLIC selecta::core)
set_target_properties(ms_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_definitions(ms_core PUBLIC _USE_MATH_DEFINES)
    target_compile_options(ms_core PRIVATE /utf-8)
else()
    target_compile_options(ms_core PRIVATE -Wall -Wextra)
endif()

if(MS_BUILD_TESTS)
    enable_testing()
    add_executable(ms_golden tests/EngineGolden.cpp)
    target_link_libraries(ms_golden PRIVATE ms_core)
    if(MSVC)
        target_compile_options(ms_golden PRIVATE /utf-8)
    endif()
    add_test(NAME engine_matches_sketch COMMAND ms_golden ${CMAKE_SOURCE_DIR})
    add_executable(ms_performance tests/PerformanceTests.cpp)
    target_link_libraries(ms_performance PRIVATE ms_core)
    if(MSVC)
        target_compile_options(ms_performance PRIVATE /utf-8)
    endif()
    add_test(NAME flips_survive_shared_modules COMMAND ms_performance ${CMAKE_SOURCE_DIR})
endif()

# ---------------------------------------------------------------------------
# Plugin
if(MS_BUILD_PLUGIN)
    include(FetchContent)
    if(MS_JUCE_DIR)
        add_subdirectory(${MS_JUCE_DIR} JUCE EXCLUDE_FROM_ALL)
    else()
        FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 9.0.7 GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(JUCE)
    endif()

    set(MS_FORMATS VST3 Standalone)
    if(APPLE)
        list(APPEND MS_FORMATS AU)   # Logic and GarageBand
    endif()

    juce_add_plugin(MobiusSelecta
        COMPANY_NAME "Omnico Audio"
        BUNDLE_ID com.omnicoaudio.mobiusselecta.v${PROJECT_VERSION_MAJOR}-${PROJECT_VERSION_MINOR}
        VERSION ${PROJECT_VERSION}
        DESCRIPTION "Drum sequencer whose loop comes back flipped"
        PLUGIN_MANUFACTURER_CODE Omni
        PLUGIN_CODE ${MS_PLUGIN_CODE}
        FORMATS ${MS_FORMATS}
        PRODUCT_NAME "${MS_PRODUCT_NAME}"
        PLUGIN_NAME "${MS_PRODUCT_NAME}"
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT TRUE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        COPY_PLUGIN_AFTER_BUILD FALSE
        VST3_CATEGORIES Instrument Drum)

    selecta_add_clap(MobiusSelecta "com.omnicoaudio.mobiusselecta.v${PROJECT_VERSION_MAJOR}-${PROJECT_VERSION_MINOR}")
    selecta_add_juce_layer(MobiusSelecta)

    juce_add_binary_data(ms_data SOURCES presets/presets.json assets/samples/texture.wav)

    target_sources(MobiusSelecta PRIVATE Source/plugin/PluginProcessor.cpp Source/plugin/PluginEditor.cpp)
    target_include_directories(MobiusSelecta PRIVATE Source/plugin)
    target_compile_definitions(MobiusSelecta PUBLIC
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0
        JUCE_MODAL_LOOPS_PERMITTED=1) # only so the snapshot tool can run a message loop; the plugin never opens a modal loop
    if(MSVC)
        target_compile_options(MobiusSelecta PRIVATE /utf-8)
    endif()
    if(UNIX AND NOT APPLE)
        target_compile_definitions(MobiusSelecta PUBLIC JUCE_ALSA=0 JUCE_JACK=0 JUCE_USE_XRANDR=0 JUCE_USE_XINERAMA=0 JUCE_USE_XCURSOR=0 JUCE_USE_XINPUT=0 JUCE_USE_XRENDER=0)
    endif()
    target_link_libraries(MobiusSelecta
        PRIVATE ms_core ms_data juce::juce_audio_utils juce::juce_audio_formats
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)
endif()

if(MS_BUILD_PLUGIN AND MS_BUILD_TESTS)
    add_executable(ms_plugin_tests tests/PluginTests.cpp)
    target_include_directories(ms_plugin_tests PRIVATE $<TARGET_PROPERTY:MobiusSelecta,INCLUDE_DIRECTORIES>)
    target_compile_definitions(ms_plugin_tests PRIVATE $<TARGET_PROPERTY:MobiusSelecta,COMPILE_DEFINITIONS>)
    target_link_libraries(ms_plugin_tests PRIVATE MobiusSelecta)
    if(MSVC)
        target_compile_options(ms_plugin_tests PRIVATE /utf-8)
    endif()
    add_test(NAME plugin COMMAND ms_plugin_tests)
endif()

option(MS_BUILD_SNAPSHOT "Build a tool that renders the editor to a PNG" OFF)
if(MS_BUILD_PLUGIN AND MS_BUILD_SNAPSHOT)
    add_executable(ms_editor_snapshot tools/EditorSnapshot.cpp)
    target_include_directories(ms_editor_snapshot PRIVATE $<TARGET_PROPERTY:MobiusSelecta,INCLUDE_DIRECTORIES>)
    target_compile_definitions(ms_editor_snapshot PRIVATE $<TARGET_PROPERTY:MobiusSelecta,COMPILE_DEFINITIONS>)
    target_link_libraries(ms_editor_snapshot PRIVATE MobiusSelecta)
endif()
