# One test executable per ownership area so parallel work never collides:
#   tests/core/*.cpp -> hs_tests_core   (MIDI file, note ops, resampler, engine facade)
#   tests/dsp/*.cpp  -> hs_tests_dsp    (pitch tracking, voice, drums, tempo)
#   tests/ai/*.cpp   -> hs_tests_ai     (ONNX Runtime + Basic Pitch)
# Sources are globbed: drop a .cpp into the folder and re-run the build.

function(hs_add_test_suite name)
    file(GLOB _sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${name}/*.cpp")
    if(NOT _sources)
        return()
    endif()
    add_executable(hs_tests_${name} ${_sources} "${CMAKE_CURRENT_SOURCE_DIR}/harness/hs_test_main.cpp")
    target_include_directories(hs_tests_${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/harness")
    target_link_libraries(hs_tests_${name} PRIVATE hs_core)
    target_compile_definitions(hs_tests_${name} PRIVATE
        NOMINMAX _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS
        HS_TEST_ORT_LIBRARY="${HS_ORT_SHARED_LIB}"
        HS_TEST_MODEL_FILE="${HS_MODEL_FILE}"
        HS_TEST_SEPARATION_MODEL="${HS_SEPARATION_MODEL_FILE}"
        HS_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
        HS_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}/output")
    if(MSVC)
        target_compile_options(hs_tests_${name} PRIVATE /W4 /utf-8)
    endif()
    add_test(NAME ${name} COMMAND hs_tests_${name})
endfunction()

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/output")

hs_add_test_suite(core)
hs_add_test_suite(dsp)
hs_add_test_suite(ai)
hs_add_test_suite(qa)   # independent QA: real-recording evaluation, regression tests for found bugs
