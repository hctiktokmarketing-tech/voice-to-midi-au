cmake_minimum_required(VERSION 3.22)

# Universal build: Intel and Apple Silicon. Runs on macOS 10.15 and later (Monterey is 12).
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS version")
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
  set(CMAKE_OSX_ARCHITECTURES "x86_64;arm64" CACHE STRING "Build architectures")
endif()

project(VoiceToMidi VERSION 1.0.0)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(JUCE
  GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
  GIT_TAG 8.0.15
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

if(APPLE)
  set(V2M_FORMATS AU)
else()
  set(V2M_FORMATS VST3)   # only used to check that the code compiles off the Mac
endif()

juce_add_plugin(VoiceToMidi
  PRODUCT_NAME "Voice to MIDI"
  COMPANY_NAME "HC Audio"
  BUNDLE_ID com.hcaudio.voicetomidi
  PLUGIN_MANUFACTURER_CODE Hcau
  PLUGIN_CODE V2mi
  FORMATS ${V2M_FORMATS}
  IS_SYNTH FALSE
  NEEDS_MIDI_INPUT FALSE
  NEEDS_MIDI_OUTPUT FALSE
  IS_MIDI_EFFECT FALSE
  AU_MAIN_TYPE kAudioUnitType_Effect
  COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(VoiceToMidi PRIVATE plugin/PluginProcessor.cpp)
target_include_directories(VoiceToMidi PRIVATE engine)
target_compile_definitions(VoiceToMidi PUBLIC
  JUCE_WEB_BROWSER=0
  JUCE_USE_CURL=0
  JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(VoiceToMidi
  PRIVATE juce::juce_audio_utils juce::juce_audio_devices
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)
