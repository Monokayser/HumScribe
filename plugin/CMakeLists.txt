# HumScribe plugin: VST3 + Standalone (+ AU on macOS).
# Sources are globbed so new files under Source/ are picked up automatically.

# VST3: FL Studio, Ableton Live, Cubase/Nuendo, Studio One, REAPER, Bitwig, Cakewalk, Reason, Mixcraft,
#       Waveform, Audacity 3.2+ and most other Windows hosts.  LV2: Ardour, Mixbus, Carla, Qtractor, ...
# (CLAP is not in JUCE 9.0.5; VST2 needs Steinberg's withdrawn SDK; AAX needs an Avid agreement.)
set(HS_PLUGIN_FORMATS VST3 LV2 Standalone)
if(APPLE)
    list(APPEND HS_PLUGIN_FORMATS AU)
endif()

juce_add_plugin(HumScribe
    PRODUCT_NAME "HumScribe"
    COMPANY_NAME "HumScribe Audio"
    BUNDLE_ID "com.humscribe.humscribe"
    PLUGIN_MANUFACTURER_CODE Hsau
    PLUGIN_CODE Hmsc
    FORMATS ${HS_PLUGIN_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT TRUE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Tools
    LV2URI "urn:humscribe:plugin:humscribe"
    LV2_PLUGIN_CLASS AnalyserPlugin
    AU_MAIN_TYPE kAudioUnitType_MusicEffect
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "HumScribe records your voice or instrument so it can turn it into MIDI notes."
    DESCRIPTION "Turn humming, singing, drums and instruments into editable MIDI"
    # App icon (window, taskbar, Start menu); regenerate with scripts/make-icon.py
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon/icon_1024.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon/icon_small_32.png")   # bold minimal variant for the taskbar

file(GLOB_RECURSE HS_PLUGIN_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/*.h")
target_sources(HumScribe PRIVATE ${HS_PLUGIN_SOURCES})
target_include_directories(HumScribe PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source")

# The Basic Pitch model (230 KB) is embedded, so the plugin works fully offline.
# Sound samples for the realistic preview instruments (plugin/Resources/samples/*) are embedded too.
file(GLOB_RECURSE HS_SAMPLE_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Resources/samples/*")
list(FILTER HS_SAMPLE_FILES EXCLUDE REGEX "(README|LICENSE|[.]md|[.]txt)$")
juce_add_binary_data(HumScribeData
    HEADER_NAME "HumScribeData.h"
    NAMESPACE HumScribeData
    SOURCES "${HS_MODEL_FILE}" ${HS_SAMPLE_FILES})
set_target_properties(HumScribeData PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_compile_definitions(HumScribe PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_USE_FLAC=1
    JUCE_USE_OGGVORBIS=1
    JUCE_REPORT_APP_USAGE=0
    # Standalone: Windows Audio (WASAPI) covers every device on Windows 10/11; skipping the
    # legacy DirectSound scan shortens app start-up.
    JUCE_DIRECTSOUND=0
    HS_ORT_RUNTIME_NAME="${HS_ORT_RUNTIME_NAME}"
    HS_VERSION_STRING="${PROJECT_VERSION}")

target_link_libraries(HumScribe
    PRIVATE
        hs_core
        HumScribeData
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags      # link-time optimisation: smaller, faster binaries
        juce::juce_recommended_warning_flags)

# Headless tools that link the plugin's shared code (processor + editor + JUCE):
#   tests/plugin/*.cpp -> HumScribeProcessorTests  (processor tests, uses tests/harness)
#   tests/ui/*.cpp     -> HumScribeUiSnapshot      (renders the editor to PNG files)
# Each is only created when its folder contains sources.
function(hs_add_plugin_tool name folder)
    file(GLOB _sources CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/tests/${folder}/*.cpp")
    if(NOT _sources)
        return()
    endif()
    add_executable(${name} ${_sources} ${ARGN})
    target_link_libraries(${name} PRIVATE HumScribe hs_core HumScribeData)
    target_include_directories(${name} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/Source"
        "${CMAKE_SOURCE_DIR}/tests/harness"
        $<TARGET_PROPERTY:HumScribe,INCLUDE_DIRECTORIES>)
    target_compile_definitions(${name} PRIVATE
        $<TARGET_PROPERTY:HumScribe,COMPILE_DEFINITIONS>
        NOMINMAX _CRT_SECURE_NO_WARNINGS
        HS_TEST_ORT_LIBRARY="${HS_ORT_SHARED_LIB}"
        HS_TEST_SEPARATION_MODEL="${HS_SEPARATION_MODEL_FILE}"
        HS_TEST_OUTPUT_DIR="${CMAKE_BINARY_DIR}/tests/output")
    add_custom_command(TARGET ${name} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${HS_ORT_SHARED_LIB}" "$<TARGET_FILE_DIR:${name}>/${HS_ORT_RUNTIME_NAME}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/tests/output"
        VERBATIM)
endfunction()

hs_add_plugin_tool(HumScribeProcessorTests plugin "${CMAKE_SOURCE_DIR}/tests/harness/hs_test_main.cpp")
hs_add_plugin_tool(HumScribeUiSnapshot ui)   # provides its own main()

# Ship ONNX Runtime next to each built binary. The engine opens it by absolute path at run time.
foreach(_format ${HS_PLUGIN_FORMATS})
    if(TARGET HumScribe_${_format})
        add_custom_command(TARGET HumScribe_${_format} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${HS_ORT_SHARED_LIB}"
                "$<TARGET_FILE_DIR:HumScribe_${_format}>/${HS_ORT_RUNTIME_NAME}"
            VERBATIM)
    endif()
endforeach()
