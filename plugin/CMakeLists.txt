# SPDX-License-Identifier: MPL-2.0
# Hivegrind FM1 as a VST3 and an Audio Unit: the firmware (generated/, tools/generate.sh) in a JUCE plugin.
cmake_minimum_required(VERSION 3.22)
file(STRINGS ${CMAKE_CURRENT_LIST_DIR}/generated/params.inc FW REGEX "HIVE_FW_VERSION")
string(REGEX MATCH "[0-9]+\\.[0-9]+(\\.[0-9]+)?" FW "${FW}")
set(CMAKE_OSX_DEPLOYMENT_TARGET 10.15 CACHE STRING "")
project(HivegrindFM1 VERSION ${FW} LANGUAGES C CXX)
if(APPLE)
  enable_language(OBJC OBJCXX)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_library(hive_firmware STATIC generated/hive_0.c generated/hive_1.c generated/hive_2.c generated/hive_3.c
  generated/wasm-rt-impl.c generated/wasm-rt-mem-impl.c src/shim.c)
target_include_directories(hive_firmware PUBLIC generated src)
# checked memory, no guard pages and no signal handlers: a plugin is a guest in its program
target_compile_definitions(hive_firmware PUBLIC WASM_RT_MEMCHECK_BOUNDS_CHECK=1 WASM_RT_USE_MMAP=0 WASM_RT_TRAP_HANDLER=hive_trap)
set_target_properties(hive_firmware PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
if(MSVC)
  target_compile_options(hive_firmware PRIVATE /O2 /w)
else()
  target_compile_options(hive_firmware PRIVATE -O2 -w)
endif()

add_executable(synth_test tests/synth_test.cpp src/Synth.cpp)
target_link_libraries(synth_test PRIVATE hive_firmware)

add_subdirectory(deps/JUCE EXCLUDE_FROM_ALL)
set(FORMATS VST3)
if(APPLE)
  list(APPEND FORMATS AU)
endif()
juce_add_plugin(HivegrindFM1
  PRODUCT_NAME "Hivegrind FM1"
  COMPANY_NAME "BestChickCorea"
  COMPANY_WEBSITE "https://bestchickcorea.github.io/hivegrind-fm1/"
  BUNDLE_ID com.bestchickcorea.hivegrindfm1
  PLUGIN_MANUFACTURER_CODE Bcco
  PLUGIN_CODE Hvg1
  DESCRIPTION "A 48-oscillator drone synth"
  FORMATS ${FORMATS}
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  NEEDS_MIDI_OUTPUT FALSE
  IS_MIDI_EFFECT FALSE
  EDITOR_WANTS_KEYBOARD_FOCUS FALSE
  VST3_CATEGORIES Instrument Synth
  AU_MAIN_TYPE kAudioUnitType_MusicDevice
  COPY_PLUGIN_AFTER_BUILD FALSE)
target_sources(HivegrindFM1 PRIVATE src/PluginProcessor.cpp src/PluginEditor.cpp src/Synth.cpp)
target_compile_definitions(HivegrindFM1 PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_MODAL_LOOPS_PERMITTED=1)                  # (for tests/plugin_test.cpp)
target_link_libraries(HivegrindFM1 PRIVATE hive_firmware juce::juce_audio_processors juce::juce_gui_basics
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

add_executable(plugin_test EXCLUDE_FROM_ALL tests/plugin_test.cpp)
target_link_libraries(plugin_test PRIVATE HivegrindFM1)
target_include_directories(plugin_test PRIVATE $<TARGET_PROPERTY:HivegrindFM1,INCLUDE_DIRECTORIES>)
target_compile_definitions(plugin_test PRIVATE $<TARGET_PROPERTY:HivegrindFM1,COMPILE_DEFINITIONS>)
