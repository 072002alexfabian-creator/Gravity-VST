cmake_minimum_required(VERSION 3.22)
project(Gravity VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(JUCE_DIR_PATH "${CMAKE_CURRENT_SOURCE_DIR}/JUCE" CACHE PATH "Carpeta de JUCE")
add_subdirectory(${JUCE_DIR_PATH} juce)

juce_add_plugin(Gravity
    PRODUCT_NAME "GRAVITY"
    COMPANY_NAME "Bob Audio"
    PLUGIN_MANUFACTURER_CODE Boba
    PLUGIN_CODE Grv1
    FORMATS VST3
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES Instrument Tools)

target_sources(Gravity PRIVATE
    src/AudioAnalyzer.cpp
    src/PluginProcessor.cpp
    src/PluginEditor.cpp)
juce_add_binary_data(GravityFonts SOURCES fonts/D-DINCondensed-Bold.ttf)
set_target_properties(GravityFonts PROPERTIES POSITION_INDEPENDENT_CODE TRUE)
target_compile_definitions(Gravity PUBLIC
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_USE_MP3AUDIOFORMAT=1 JUCE_MODAL_LOOPS_PERMITTED=$<BOOL:${GRAVITY_TESTS}>)
target_link_libraries(Gravity PRIVATE GravityFonts juce::juce_audio_utils juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags)

option(GRAVITY_TESTS "Compilar la prueba" OFF)
if(GRAVITY_TESTS)
    add_executable(gravitytest tests/test.cpp)
    target_link_libraries(gravitytest PRIVATE Gravity juce::juce_audio_utils juce::juce_dsp)
endif()
