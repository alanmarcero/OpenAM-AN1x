# OpenAM-AN1x: Hardware-Level AN1x Synthesizer Emulator (VST3 / AU / LV2 / Standalone)
cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
endif()
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" PLUGIN_VERSION LIMIT_COUNT 1)
string(STRIP "${PLUGIN_VERSION}" PLUGIN_VERSION)
project(OpenAN1x VERSION ${PLUGIN_VERSION} LANGUAGES C CXX)

if(MSVC)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/Zc:lambda>)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    link_libraries(atomic)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(OpenAMSuite)
include(CTest)

# Pure C++17 hardware emulator core (zero JUCE dependency)
set(AN1X_HW_SOURCES
    src/hw/H83002.cpp
    src/hw/Vop3Dsp.cpp
    src/hw/Yss236JitX64.cpp
    src/hw/MdspEffects.cpp
    src/hw/AN1xBoard.cpp
)
add_library(an1x_core STATIC ${AN1X_HW_SOURCES})
set_target_properties(an1x_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(an1x_core PUBLIC src)
if(MSVC)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(an1x_core PRIVATE /O2 /clang:-O3 /fp:precise /W3)
    else()
        target_compile_options(an1x_core PRIVATE /O2 /Oi /Ot /fp:precise /W3)
    endif()
else()
    target_compile_options(an1x_core PRIVATE -O3 -ffp-contract=off -Wall -Wextra)
endif()

option(OPENAN1X_BUILD_TESTS "Build standalone hardware unit tests" ON)
if(OPENAN1X_BUILD_TESTS)
    add_executable(an1x_tests tests/an1x_tests.cpp)
    target_link_libraries(an1x_tests PRIVATE an1x_core)
    add_test(NAME an1x_board_router_tests COMMAND an1x_tests --unit)

    add_executable(an1x_preset_tests tests/preset_bank_tests.cpp)
    target_compile_definitions(an1x_preset_tests PRIVATE
        OPENAN1X_PRESET_BANK="${CMAKE_CURRENT_SOURCE_DIR}/presets/Alan_M_AN1x_Bank_A.syx")
    add_test(NAME an1x_preset_bank_tests COMMAND an1x_preset_tests)
endif()

option(OPENAN1X_BUILD_PLUGIN "Build JUCE VST3 / Standalone plugin" ON)
if(OPENAN1X_BUILD_PLUGIN)
    set(OPENAN1X_JUCE_DIR "" CACHE PATH "Path to local JUCE 8 checkout (empty: FetchContent from GitHub)")
    if(OPENAN1X_JUCE_DIR)
        add_subdirectory(${OPENAN1X_JUCE_DIR} juce)
    else()
        include(FetchContent)
        FetchContent_Declare(juce
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG 8.0.9
            GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(juce)
    endif()

    set(OPENAN1X_FORMATS VST3 Standalone)
    if(APPLE)
        list(APPEND OPENAN1X_FORMATS AU)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        list(APPEND OPENAN1X_FORMATS LV2)
    endif()

    juce_add_plugin(OpenAN1x
        PRODUCT_NAME "OpenAM-AN1x"
        COMPANY_NAME "Alan Marcero"
        BUNDLE_ID "com.alanmarcero.openaman1x"
        LV2URI "https://github.com/alanmarcero/OpenAM-AN1x"
        PLUGIN_MANUFACTURER_CODE Amrc
        PLUGIN_CODE An1x
        FORMATS ${OPENAN1X_FORMATS}
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT TRUE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        COPY_PLUGIN_AFTER_BUILD FALSE
        VST3_CATEGORIES Instrument Synth
        AU_MAIN_TYPE kAudioUnitType_MusicDevice
        ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png"
        MICROPHONE_PERMISSION_ENABLED FALSE)

    juce_add_binary_data(OpenAN1xFonts
        NAMESPACE an1xfonts
        HEADER_NAME AN1xFonts.h
        SOURCES
            fonts/ArchivoCondensed-Bold.ttf
            fonts/ArchivoSemiCondensed-Bold.ttf)

    juce_add_binary_data(OpenAN1xPresets
        NAMESPACE an1xpresets
        HEADER_NAME AN1xPresets.h
        SOURCES
            presets/Alan_M_AN1x_Bank_A.syx)

    set(OPENAN1X_PLUGIN_SOURCES
        src/PluginProcessor.cpp
        src/PluginEditor.cpp
        src/ui/AN1xLcdView.cpp
        src/ui/AN1xLook.cpp
        src/ui/An1xKeyboard.cpp
    )

    target_sources(OpenAN1x PRIVATE ${OPENAN1X_PLUGIN_SOURCES})
    target_include_directories(OpenAN1x PRIVATE src)
    target_compile_definitions(OpenAN1x PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
        JUCE_REPORT_APP_USAGE=0)
    target_link_libraries(OpenAN1x
        PRIVATE
            an1x_core
            OpenAN1xFonts
            OpenAN1xPresets
            juce::juce_audio_utils
            juce::juce_gui_extra
            $<$<PLATFORM_ID:Windows>:avrt>
        PUBLIC
            juce::juce_recommended_config_flags)
    if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(OpenAN1x PUBLIC /O2 /clang:-O3)
        add_library(openan1x_clang_o3 INTERFACE)
        target_compile_options(openan1x_clang_o3 INTERFACE /O2 /clang:-O3)
        target_link_libraries(OpenAN1x PUBLIC openan1x_clang_o3)
    endif()

    openam_configure_audio_drivers(OpenAN1x)
    openam_attach_low_latency_standalone(OpenAN1x "${CMAKE_CURRENT_SOURCE_DIR}/src/suite/LowLatencyStandaloneApp.cpp")
    openam_add_clap_target(OpenAN1x "com.alanmarcero.openaman1x" instrument synthesizer polyphonic stereo)
    openam_sign_macos_bundles(OpenAN1x)

    option(OPENAN1X_SNAPSHOT "Build OpenAN1xShot headless screenshot & verification tool" ON)
    if(OPENAN1X_SNAPSHOT)
        juce_add_console_app(OpenAN1xShot PRODUCT_NAME "OpenAN1xShot")
        target_sources(OpenAN1xShot PRIVATE tools/snapshot.cpp ${OPENAN1X_PLUGIN_SOURCES})
        target_include_directories(OpenAN1xShot PRIVATE src)
        target_compile_definitions(OpenAN1xShot PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_DISPLAY_SPLASH_SCREEN=0
            JUCE_REPORT_APP_USAGE=0
            JUCE_STANDALONE_APPLICATION=1
            JucePlugin_Build_Standalone=0
            JUCE_MODAL_LOOPS_PERMITTED=1
            JucePlugin_VersionString="${PLUGIN_VERSION}")
        target_link_libraries(OpenAN1xShot PRIVATE
            an1x_core
            OpenAN1xFonts
            OpenAN1xPresets
            juce::juce_audio_utils
            juce::juce_gui_extra
            juce::juce_recommended_config_flags
            $<$<PLATFORM_ID:Windows>:avrt>)
        if(MSVC)
            target_link_options(OpenAN1xShot PRIVATE /STACK:16777216)
        endif()
        add_test(NAME an1x_ui_suite_checks COMMAND OpenAN1xShot --verify-ui)
        add_test(NAME an1x_stuck_notes COMMAND OpenAN1xShot --stuck-notes)
        set_tests_properties(an1x_stuck_notes PROPERTIES SKIP_RETURN_CODE 77)
        add_test(NAME an1x_rom_search COMMAND OpenAN1xShot --rom-search)
        set_tests_properties(an1x_rom_search PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT
            "HOME=${CMAKE_CURRENT_BINARY_DIR}/rom_search_home;CFFIXED_USER_HOME=${CMAKE_CURRENT_BINARY_DIR}/rom_search_home")
    endif()
endif()
