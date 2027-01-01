cmake_minimum_required(VERSION 3.22)

# macOS: x86_64 for local builds; CI and releases build Universal with
# -DCMAKE_OSX_ARCHITECTURES="x86_64;arm64" (make build-universal).
set(CMAKE_OSX_ARCHITECTURES "x86_64" CACHE STRING "Build architecture for macOS")
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS deployment version" FORCE)

project(Reza VERSION 1.0.0 LANGUAGES C CXX)

# A release supplies the suite tag at build time; unlabelled development builds
# use 0.9.0 and must not be mistaken for a published beta.
set(VALONGO_RELEASE_TAG "$ENV{VALONGO_RELEASE_TAG}")
if(VALONGO_RELEASE_TAG STREQUAL "")
    set(PROJECT_VERSION "0.9.0")
elseif(VALONGO_RELEASE_TAG MATCHES "^v?1\\.0\\.0-beta\\.([1-9][0-9]*)$")
    set(_valongo_beta "${CMAKE_MATCH_1}")
    if(_valongo_beta GREATER 255)
        message(FATAL_ERROR "Beta number exceeds the Audio Unit version limit")
    endif()
    set(PROJECT_VERSION "0.9.${_valongo_beta}")
else()
    message(FATAL_ERROR "Invalid VALONGO_RELEASE_TAG: ${VALONGO_RELEASE_TAG}")
endif()
message(STATUS "Valongo plug-in version: ${PROJECT_VERSION}")


set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)
include(CTest)

option(VALONGO_COPY_PLUGINS "Copy built plug-ins to the user plug-in directories" ON)

# --- Windows and Linux (before JUCE, so its modules get the same flags) ------
if(MSVC)
    # Static C runtime: the plug-ins run on a clean PC, without the Visual C++ redistributable.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    # Not for the resource compiler (JUCE generates .rc files), which rejects these.
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:/utf-8;/bigobj>" "$<$<COMPILE_LANGUAGE:CXX>:/permissive-;/Zc:__cplusplus>")
    add_compile_definitions(NOMINMAX _USE_MATH_DEFINES)
    # .pdb files for Release too (M1-33.10): the packaging scripts archive them; the installer never ships them.
    # /Z7 keeps the debug information in each object file, so that a compiler cache can store it. The linker still writes the .pdb.
    add_compile_options("$<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:C,CXX>>:/Z7>")
    add_link_options("$<$<CONFIG:Release>:/DEBUG:FULL>" "$<$<CONFIG:Release>:/OPT:REF>" "$<$<CONFIG:Release>:/OPT:ICF>")
    set(REZA_WARNINGS /W4)
else()
    set(REZA_WARNINGS -Wall -Wextra -Wpedantic)
endif()
if(UNIX AND NOT APPLE)
    include(CheckSymbolExists)
    check_symbol_exists(shm_open "sys/mman.h" VALONGO_SHM_OPEN_IN_LIBC) # the Link bus; librt before glibc 2.34
    if(NOT VALONGO_SHM_OPEN_IN_LIBC)
        link_libraries(rt)
    endif()
endif()

set(REZA_FORMATS VST3)
if(APPLE)
    list(APPEND REZA_FORMATS AU)
endif()

# Pin JUCE 8.0.16-security (AGPLv3)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.16-security
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(JUCE)

include(cmake/ApplyJuceLinuxXdndPatch.cmake)
FetchContent_GetProperties(JUCE SOURCE_DIR _valongo_juce_source_dir)
valongo_apply_juce_linux_xdnd_patch("${_valongo_juce_source_dir}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/patches/juce-linux-xdnd.patch")

# ---- Factory library generator (pure C++17): library/ -> build/generated/RezaFactoryLibrary.h ----
add_executable(reza_library_gen
    tools/library_gen.cpp
    Source/RezaState.cpp
)

target_include_directories(reza_library_gen PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/Source
    ${CMAKE_CURRENT_SOURCE_DIR}/tools
)

target_compile_options(reza_library_gen PRIVATE
    ${REZA_WARNINGS}
)

set(REZA_GENERATED_DIR ${CMAKE_BINARY_DIR}/generated)
set(REZA_FACTORY_LIBRARY_HEADER ${REZA_GENERATED_DIR}/RezaFactoryLibrary.h)
set(REZA_ENGINE_909_HEADER ${REZA_GENERATED_DIR}/RezaEngine909Data.h)
set(REZA_ENGINE_808_HEADER ${REZA_GENERATED_DIR}/RezaEngine808Data.h)
set(REZA_ENGINE_606_HEADER ${REZA_GENERATED_DIR}/RezaEngine606Data.h)
set(REZA_ENGINE_707_HEADER ${REZA_GENERATED_DIR}/RezaEngine707Data.h)
set(REZA_ENGINE_SYN_HEADER ${REZA_GENERATED_DIR}/RezaEngineSynData.h)
set(REZA_ENGINE_ROMS_HEADER ${REZA_GENERATED_DIR}/RezaEngineRoms.h)

# ROM tables: 6-bit tables for the CLUB voices (club/{chat,hat,crash,ride}.wav) and 8-bit tables for the PCM ones
# (pcm/*.wav, 15 files). REZA_ROMS_DIR is the folder that holds both; the default is the CC0 set in library/roms
# (traceability in library/roms/SOURCES.md). Pass -DREZA_ROMS_DIR=OFF (or an empty value) to synthesize every table
# by DSP from library/engines/club.xml and pcm.xml instead. A relative path is resolved against the source tree.
set(REZA_ROMS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/library/roms" CACHE STRING "Folder with the ROM WAVs (club/ and pcm/ subfolders); OFF or empty = DSP synthesis")
set(_reza_roms_dir "${REZA_ROMS_DIR}")
string(STRIP "${_reza_roms_dir}" _reza_roms_dir)
if(_reza_roms_dir STREQUAL "" OR _reza_roms_dir MATCHES "^(OFF|off|FALSE|false|NO|no|0|N|n)$")
    set(REZA_ROMS_ENABLED OFF)
else()
    set(REZA_ROMS_ENABLED ON)
    get_filename_component(_reza_roms_dir "${_reza_roms_dir}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

if(REZA_ROMS_ENABLED)
    set(REZA_ROMS_909_DIR "${_reza_roms_dir}/club")
    set(REZA_ROMS_707_DIR "${_reza_roms_dir}/pcm")
    set(REZA_ROM_FILES
        "${REZA_ROMS_909_DIR}/chat.wav"
        "${REZA_ROMS_909_DIR}/hat.wav"
        "${REZA_ROMS_909_DIR}/crash.wav"
        "${REZA_ROMS_909_DIR}/ride.wav"
    )
    foreach(_rom707 IN ITEMS bd_n36 bd_n35 sd_n38 sd_n40 clap_n39 rim_n37 lt_n41 mt_n45 ht_n48 chh_n42 ohh_n46 crash_n49 ride_n51 cow_n56 tamb_n54)
        list(APPEND REZA_ROM_FILES "${REZA_ROMS_707_DIR}/${_rom707}.wav")
    endforeach()
    foreach(_rom_file IN LISTS REZA_ROM_FILES)
        if(NOT EXISTS "${_rom_file}")
            message(FATAL_ERROR "REZA_ROMS_DIR='${REZA_ROMS_DIR}' requires ${_rom_file} (or pass -DREZA_ROMS_DIR=OFF for DSP synthesis)")
        endif()
    endforeach()
    set(REZA_ROM_GEN_ARGS --roms ${REZA_ROMS_909_DIR} --roms-pcm ${REZA_ROMS_707_DIR})
    set(REZA_ROM_GEN_DEPS ${REZA_ROM_FILES})
    message(STATUS "Reza ROMs: WAV tables from ${_reza_roms_dir}")
else()
    set(REZA_ROM_GEN_ARGS --synth-roms)
    set(REZA_ROM_GEN_DEPS)
    message(STATUS "Reza ROMs: REZA_ROMS_DIR is OFF (DSP synthesis from library/engines/club.xml and pcm.xml)")
endif()

# Any change under library/ (kits, manifest, samples, engines) re-validates and regenerates headers.
file(GLOB_RECURSE REZA_LIBRARY_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/library/*)
list(FILTER REZA_LIBRARY_FILES EXCLUDE REGEX "\\.DS_Store$")

add_custom_command(
    OUTPUT ${REZA_FACTORY_LIBRARY_HEADER} ${REZA_ENGINE_909_HEADER} ${REZA_ENGINE_808_HEADER} ${REZA_ENGINE_606_HEADER} ${REZA_ENGINE_707_HEADER} ${REZA_ENGINE_SYN_HEADER} ${REZA_ENGINE_ROMS_HEADER}
    COMMAND reza_library_gen ${CMAKE_CURRENT_SOURCE_DIR}/library ${REZA_FACTORY_LIBRARY_HEADER} ${REZA_ENGINE_909_HEADER} ${REZA_ENGINE_ROMS_HEADER} --engine-warm ${REZA_ENGINE_808_HEADER} --engine-snap ${REZA_ENGINE_606_HEADER} --engine-pcm ${REZA_ENGINE_707_HEADER} --engine-reza ${REZA_ENGINE_SYN_HEADER} ${REZA_ROM_GEN_ARGS}
    DEPENDS reza_library_gen ${REZA_LIBRARY_FILES} ${REZA_ROM_GEN_DEPS}
    COMMENT "Validating library/ and generating RezaFactoryLibrary.h, RezaEngine909Data.h, RezaEngine808Data.h, RezaEngine606Data.h, RezaEngine707Data.h, RezaEngineSynData.h and RezaEngineRoms.h"
    VERBATIM
)

add_custom_target(reza_factory_library DEPENDS ${REZA_FACTORY_LIBRARY_HEADER} ${REZA_ENGINE_909_HEADER} ${REZA_ENGINE_808_HEADER} ${REZA_ENGINE_606_HEADER} ${REZA_ENGINE_707_HEADER} ${REZA_ENGINE_SYN_HEADER} ${REZA_ENGINE_ROMS_HEADER})

# ---- Main Instrument Plugin Target (VST3; AU too on macOS) ----
juce_add_plugin(Reza
    COMPANY_NAME               "Valongo Audio"
    BUNDLE_ID                  "com.valongoaudio.reza"
    PRODUCT_NAME               "Reza"
    PLUGIN_MANUFACTURER_CODE   Vlng
    PLUGIN_CODE                Reza
    FORMATS                    ${REZA_FORMATS}
    IS_SYNTH                   TRUE
    NEEDS_MIDI_INPUT           TRUE
    NEEDS_MIDI_OUTPUT          FALSE
    IS_MIDI_EFFECT             FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD    ${VALONGO_COPY_PLUGINS}
    VST3_CATEGORIES            Instrument Drum
    AU_MAIN_TYPE               kAudioUnitType_MusicDevice
)

juce_generate_juce_header(Reza)

target_sources(Reza PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/RezaState.cpp
    Source/ui/MixerConsoleView.cpp
    Source/ui/RezaWidgets.cpp
    Source/ui/VoicePanels.cpp
)

target_include_directories(Reza PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/Source
    ${REZA_GENERATED_DIR}
)
add_dependencies(Reza reza_factory_library)

target_compile_definitions(Reza PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
)

target_link_libraries(Reza
    PRIVATE
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

# ---- Stack frame guard ----
# A Windows thread has 1 MB of stack: a function of the plug-in code must not take more than 64 KB of it (keep a DrumEngine
# and the like on the heap). Clang and GCC only, not Debug. It covers Source/*.cpp, not JUCE or the tests.
# Limit: with link time optimisation the compiler does not report frames, so the Release build of the plug-in does NOT check
# this. Check with: cmake -B build-frames -DCMAKE_BUILD_TYPE=RelWithDebInfo -DVALONGO_COPY_PLUGINS=OFF, then build Reza_VST3.
if(NOT MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        set(frame_flags -Werror=frame-larger-than=65536)
    else()
        set(frame_flags -Wframe-larger-than=65536 -Werror=frame-larger-than) # Clang ignores the -Werror=...=65536 spelling
    endif()
    file(GLOB_RECURSE plugin_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Source/*.cpp")
    foreach(flag IN LISTS frame_flags)
        set_property(SOURCE ${plugin_sources} APPEND PROPERTY COMPILE_OPTIONS "$<$<NOT:$<CONFIG:Debug>>:${flag}>")
    endforeach()
endif()

# ---- Pure C++17 Unit Tests (zero JUCE dependency) ----
add_executable(reza_tests
    common/test_main.cpp
    Source/RezaState.cpp
    tests/test_params.cpp
    tests/test_state.cpp
    tests/test_dsp_primitives.cpp
    tests/test_voices.cpp
    tests/test_tom_registers.cpp
    tests/test_master_bus.cpp
    tests/test_room_reverb.cpp
    tests/test_room_duck.cpp
    tests/test_randomizer.cpp
    tests/test_session_tools.cpp
    tests/test_scope_and_input.cpp
    tests/test_kit_metrics.cpp
    tests/test_kit_loudness.cpp
    tests/test_library_manifest.cpp
    tests/test_library_validator.cpp
    tests/test_factory_kits.cpp
    tests/test_noalloc.cpp
    tests/test_engine_safety.cpp
    tests/test_midi_router.cpp
    tests/test_pitch_bend.cpp
    tests/test_cc_map.cpp
    tests/test_cc_override.cpp
    tests/test_midi_learn.cpp
    tests/test_last_cc.cpp
    tests/test_gear_visibility.cpp
    tests/test_engine_808.cpp
    tests/test_engine_606.cpp
    tests/test_engine_707.cpp
    tests/test_engine_syn.cpp
    tests/test_engine_data_override.cpp
    tests/test_sample_slot.cpp
    tests/test_channel_eq_comp.cpp
    tests/test_channel_strip_ui.cpp
    tests/test_sculpt_ui.cpp
    tests/test_syn_ui.cpp
    tests/test_engine_ui.cpp
    tests/test_voice_chain.cpp
    tests/test_slot_sleep.cpp
    tests/test_link.cpp
)

target_include_directories(reza_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/Source
    ${CMAKE_CURRENT_SOURCE_DIR}/tools
    ${CMAKE_CURRENT_SOURCE_DIR}/common
    ${REZA_GENERATED_DIR}
)
add_dependencies(reza_tests reza_factory_library)

target_compile_options(reza_tests PRIVATE
    ${REZA_WARNINGS}
)

# Tests read versioned assets (library/) through this path.
target_compile_definitions(reza_tests PRIVATE REZA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

add_test(NAME reza_tests COMMAND reza_tests)

# Every menu opens with Reza's style (Source/ui/RezaLookAndFeel.h).
add_test(NAME menu_style COMMAND ${CMAKE_COMMAND} -DROOT=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckMenus.cmake)

# The paths handed to the host's drag & drop (V137). Its own binary: it needs juce_core, and reza_tests links no JUCE.
add_executable(reza_drag_tests common/test_main.cpp tests/test_externaldrag.cpp)
target_include_directories(reza_drag_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/Source ${CMAKE_CURRENT_SOURCE_DIR}/common)
target_compile_definitions(reza_drag_tests PRIVATE JUCE_USE_CURL=0)
target_compile_options(reza_drag_tests PRIVATE ${REZA_WARNINGS})
target_link_libraries(reza_drag_tests PRIVATE juce::juce_core)
add_test(NAME reza_drag_tests COMMAND reza_drag_tests)

# ---- Pure C++17 CLI WAV Audit Tool (zero JUCE dependency) ----
add_executable(reza_render
    tools/reza_render.cpp
    Source/RezaState.cpp
)

target_include_directories(reza_render PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/Source
    ${CMAKE_CURRENT_SOURCE_DIR}/tools
    ${REZA_GENERATED_DIR}
)
add_dependencies(reza_render reza_factory_library)

target_compile_options(reza_render PRIVATE
    ${REZA_WARNINGS}
)

# ---- Library validator (pure C++17) ----
add_executable(reza_validate_library
    tools/validate_library.cpp
    Source/RezaState.cpp
)

target_include_directories(reza_validate_library PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/Source
    ${CMAKE_CURRENT_SOURCE_DIR}/tools
)

target_compile_options(reza_validate_library PRIVATE
    ${REZA_WARNINGS}
)

# ---- Factory kits installer (pure C++17): `make build` runs it to refresh installed Kits/Factory/ ----
add_executable(reza_factory_kits_install
    tools/install_factory_kits.cpp
    Source/RezaState.cpp
)

target_include_directories(reza_factory_kits_install PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/Source
    ${CMAKE_CURRENT_SOURCE_DIR}/tools
    ${REZA_GENERATED_DIR}
)
add_dependencies(reza_factory_kits_install reza_factory_library)

target_compile_options(reza_factory_kits_install PRIVATE
    ${REZA_WARNINGS}
)

# ---- UI Snapshot Renderer (renders real RezaAudioProcessorEditor to PNG) ----
juce_add_console_app(reza_ui_snapshot
    PRODUCT_NAME "reza_ui_snapshot"
)

juce_generate_juce_header(reza_ui_snapshot)

target_sources(reza_ui_snapshot PRIVATE
    tools/reza_ui_snapshot.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/RezaState.cpp
    Source/ui/MixerConsoleView.cpp
    Source/ui/RezaWidgets.cpp
    Source/ui/VoicePanels.cpp
)

target_include_directories(reza_ui_snapshot PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/Source
    ${REZA_GENERATED_DIR}
)
add_dependencies(reza_ui_snapshot reza_factory_library)

target_compile_definitions(reza_ui_snapshot PRIVATE
    REZA_UI_SNAPSHOT=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JucePlugin_Name="Reza"
)

target_link_libraries(reza_ui_snapshot PRIVATE
    juce::juce_audio_utils
)
