cmake_minimum_required(VERSION 3.22)

# These must be set before project(), or CMake ignores them and builds for the
# build machine's own macOS version and CPU only.
# Universal binary (Apple Silicon + Intel), loadable on macOS 11 Big Sur and later.
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Mac CPU architectures")
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

project(RefMatch VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(REFMATCH_BUILD_PLUGIN "Build the JUCE plug-in (needs JUCE)" ON)
option(REFMATCH_BUILD_TESTS "Build the core unit tests" ON)

# ---------------------------------------------------------------------------
# Core analysis library (no JUCE dependency, unit tested)
add_library(refmatch_core STATIC
    core/src/FFT.cpp
    core/src/LoudnessMeter.cpp
    core/src/Spectrum.cpp
    core/src/MatchEQ.cpp
    core/src/SpotifyPreview.cpp)
target_include_directories(refmatch_core PUBLIC core/include)
set_target_properties(refmatch_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_definitions(refmatch_core PUBLIC _USE_MATH_DEFINES)
endif()

if(REFMATCH_BUILD_TESTS)
    enable_testing()
    add_executable(refmatch_tests tests/CoreTests.cpp)
    target_link_libraries(refmatch_tests PRIVATE refmatch_core)
    add_test(NAME refmatch_tests COMMAND refmatch_tests)
endif()

# ---------------------------------------------------------------------------
# Plug-in
if(REFMATCH_BUILD_PLUGIN)
    # Point JUCE_DIR at a local JUCE checkout, or let CMake download it.
    set(JUCE_DIR "" CACHE PATH "Path to a JUCE checkout (optional)")
    if(JUCE_DIR)
        add_subdirectory(${JUCE_DIR} JUCE)
    else()
        include(FetchContent)
        FetchContent_Declare(JUCE
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG 8.0.4
            GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(JUCE)
    endif()

    juce_add_plugin(RefMatch
        COMPANY_NAME "RefMatch"
        BUNDLE_ID "com.refmatch.refmatch"
        PLUGIN_MANUFACTURER_CODE Rfmt
        PLUGIN_CODE Rfm1
        FORMATS AU VST3 Standalone
        PRODUCT_NAME "RefMatch"
        IS_SYNTH FALSE
        NEEDS_MIDI_INPUT FALSE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        COPY_PLUGIN_AFTER_BUILD FALSE
        VST3_CATEGORIES Fx Analyzer EQ
        AU_MAIN_TYPE kAudioUnitType_Effect)

    target_sources(RefMatch PRIVATE
        plugin/Source/PluginProcessor.cpp
        plugin/Source/PluginEditor.cpp
        plugin/Source/SpectrumView.cpp
        plugin/Source/ReferenceTrack.cpp)

    target_compile_definitions(RefMatch PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_DISPLAY_SPLASH_SCREEN=0)

    target_link_libraries(RefMatch
        PRIVATE
            refmatch_core
            juce::juce_audio_utils
            juce::juce_dsp
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
endif()

# ---------------------------------------------------------------------------
# Integration test that drives the real processor + editor (Linux/macOS CI)
option(REFMATCH_BUILD_PLUGIN_TESTS "Build the plug-in integration test" OFF)
if(REFMATCH_BUILD_PLUGIN AND REFMATCH_BUILD_PLUGIN_TESTS)
    juce_add_console_app(RefMatchPluginTests PRODUCT_NAME "RefMatchPluginTests")
    target_sources(RefMatchPluginTests PRIVATE
        tests/PluginTests.cpp
        plugin/Source/PluginProcessor.cpp
        plugin/Source/PluginEditor.cpp
        plugin/Source/SpectrumView.cpp
        plugin/Source/ReferenceTrack.cpp)
    target_compile_definitions(RefMatchPluginTests PRIVATE
        JucePlugin_Name="RefMatch"
        JUCE_MODAL_LOOPS_PERMITTED=1
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_USE_MP3AUDIOFORMAT=1)
    target_link_libraries(RefMatchPluginTests PRIVATE
        refmatch_core
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_recommended_config_flags)
endif()
