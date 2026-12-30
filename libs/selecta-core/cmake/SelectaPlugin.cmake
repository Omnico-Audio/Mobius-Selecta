# selecta_add_juce_layer(): the JUCE half of selecta-core, compiled into the plugin that uses it.
# Call after juce_add_plugin(<target> ...).
set(SELECTA_CORE_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." CACHE INTERNAL "")
function(selecta_add_juce_layer target)
    target_sources(${target} PRIVATE "${SELECTA_CORE_ROOT}/juce/selecta_juce/HostKit.cpp" "${SELECTA_CORE_ROOT}/juce/selecta_juce/Controls.cpp")
    target_include_directories(${target} PUBLIC "${SELECTA_CORE_ROOT}/juce")
    target_link_libraries(${target} PUBLIC selecta::core)
endfunction()

# selecta_formats(<out-var>): VST3 and Standalone everywhere, plus AU on macOS. Pass the result to juce_add_plugin's FORMATS.
function(selecta_formats out)
    set(f VST3 Standalone)
    if(UNIX AND NOT APPLE)
        set(f VST3)
    endif()
    if(APPLE)
        list(APPEND f AU)
    endif()
    set(${out} ${f} PARENT_SCOPE)
endfunction()

# selecta_add_clap(<target> <clap-id>): adds a CLAP build. JUCE 9 has none of its own, so this uses
# clap-juce-extensions (MIT), at the commit Mobius Selecta already uses.
function(selecta_add_clap target clap_id)
    if(NOT COMMAND clap_juce_extensions_plugin)
        if(SELECTA_CLAP_DIR)
            add_subdirectory(${SELECTA_CLAP_DIR} clap-juce-extensions EXCLUDE_FROM_ALL)
        else()
            include(FetchContent)
            FetchContent_Declare(clap-juce-extensions GIT_REPOSITORY https://github.com/free-audio/clap-juce-extensions.git
                GIT_TAG 86d8ada7fce5fb05d728f20032eb790f2a88647d GIT_SUBMODULES_RECURSE TRUE)
            FetchContent_MakeAvailable(clap-juce-extensions)
        endif()
    endif()
    clap_juce_extensions_plugin(TARGET ${target} CLAP_ID ${clap_id} CLAP_FEATURES instrument drum-machine stereo)
endfunction()
