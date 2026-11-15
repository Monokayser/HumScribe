# HumScribe plugin: VST3 + Standalone (+ AU on macOS).
# Sources are globbed so new files under Source/ are picked up automatically.

set(HS_PLUGIN_FORMATS VST3 Standalone)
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
    AU_MAIN_TYPE kAudioUnitType_MusicEffect
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "HumScribe records your voice or instrument so it can turn it into MIDI notes."
    DESCRIPTION "Turn humming, singing, drums and instruments into editable MIDI")

file(GLOB_RECURSE HS_PLUGIN_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/*.h")
target_sources(HumScribe PRIVATE ${HS_PLUGIN_SOURCES})
target_include_directories(HumScribe PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source")

# The Basic Pitch model (230 KB) is embedded, so the plugin works fully offline.
juce_add_binary_data(HumScribeData
    HEADER_NAME "HumScribeData.h"
    NAMESPACE HumScribeData
    SOURCES "${HS_MODEL_FILE}")
set_target_properties(HumScribeData PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_compile_definitions(HumScribe PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_USE_FLAC=1
    JUCE_USE_OGGVORBIS=1
    JUCE_REPORT_APP_USAGE=0
    HS_ORT_RUNTIME_NAME="${HS_ORT_RUNTIME_NAME}"
    HS_VERSION_STRING="${PROJECT_VERSION}")

target_link_libraries(HumScribe
    PRIVATE
        hs_core
        HumScribeData
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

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
