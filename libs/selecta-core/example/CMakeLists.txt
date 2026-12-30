# Demo plugin: every shared module wired into one small JUCE plugin, and the tests that drive it.
include(FetchContent)
if(SELECTA_JUCE_DIR)
    add_subdirectory(${SELECTA_JUCE_DIR} JUCE EXCLUDE_FROM_ALL)
else()
    FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 9.0.7 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()
selecta_formats(formats)
juce_add_plugin(SelectaCoreDemo
    COMPANY_NAME "Omnico Audio" BUNDLE_ID com.omnicoaudio.selectacoredemo.v0-1 VERSION ${PROJECT_VERSION}
    PLUGIN_MANUFACTURER_CODE Omni PLUGIN_CODE Sc01 FORMATS ${formats}
    PRODUCT_NAME "Selecta Core Demo" PLUGIN_NAME "Selecta Core Demo" DESCRIPTION "Shared Selecta engines, wired together"
    IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE NEEDS_MIDI_OUTPUT TRUE IS_MIDI_EFFECT FALSE VST3_CATEGORIES Instrument Drum)
target_sources(SelectaCoreDemo PRIVATE Demo.cpp)
target_compile_definitions(SelectaCoreDemo PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_MODAL_LOOPS_PERMITTED=1) # only so the tests can run a message loop
if(UNIX AND NOT APPLE)
    target_compile_definitions(SelectaCoreDemo PUBLIC JUCE_ALSA=0 JUCE_JACK=0 JUCE_USE_XRANDR=0 JUCE_USE_XINERAMA=0 JUCE_USE_XCURSOR=0 JUCE_USE_XINPUT=0 JUCE_USE_XRENDER=0)
endif()
target_link_libraries(SelectaCoreDemo PRIVATE juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
selecta_add_juce_layer(SelectaCoreDemo)
selecta_add_clap(SelectaCoreDemo "com.omnicoaudio.selectacoredemo.v0-1")

if(SELECTA_BUILD_TESTS)
    add_executable(selecta_juce_tests ../tests/JuceTests.cpp)
    target_include_directories(selecta_juce_tests PRIVATE . $<TARGET_PROPERTY:SelectaCoreDemo,INCLUDE_DIRECTORIES>)
    target_compile_definitions(selecta_juce_tests PRIVATE $<TARGET_PROPERTY:SelectaCoreDemo,COMPILE_DEFINITIONS>)
    target_link_libraries(selecta_juce_tests PRIVATE SelectaCoreDemo)
    add_test(NAME juce COMMAND selecta_juce_tests)
endif()
