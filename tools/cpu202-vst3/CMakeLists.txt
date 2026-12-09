cmake_minimum_required(VERSION 3.22)
project(CPU202Lab VERSION 0.1.0 LANGUAGES C CXX)

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.2
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(CPU202Lab
    COMPANY_NAME "CPU-202 Lab"
    BUNDLE_ID "audio.cpu202.lab"
    PLUGIN_MANUFACTURER_CODE C2Lb
    PLUGIN_CODE C202
    FORMATS AU VST3 Standalone
    PRODUCT_NAME "CPU-202 Lab"
    DESCRIPTION "Monophonic CPU-202-inspired synthesizer and filter audition tool"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Instrument Synth
    AU_MAIN_TYPE kAudioUnitType_MusicDevice)

juce_generate_juce_header(CPU202Lab)
target_sources(CPU202Lab PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)
target_compile_features(CPU202Lab PRIVATE cxx_std_17)
target_compile_definitions(CPU202Lab PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(CPU202Lab PRIVATE
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags
           juce::juce_recommended_lto_flags
           juce::juce_recommended_warning_flags)
