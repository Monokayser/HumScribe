# hs_core: the transcription engine. Plain C++17, no JUCE, no DAW knowledge.
# Sources are globbed so new files under src/ are picked up without editing this file.
file(GLOB_RECURSE HS_CORE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/hs/*.h")

add_library(hs_core STATIC ${HS_CORE_SOURCES})
target_include_directories(hs_core
    PUBLIC  "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${HS_ORT_INCLUDE_DIR}")
target_compile_definitions(hs_core PRIVATE ORT_API_MANUAL_INIT NOMINMAX _USE_MATH_DEFINES)

if(MSVC)
    target_compile_options(hs_core PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(hs_core PRIVATE -Wall -Wextra)
    if(NOT APPLE)
        target_link_libraries(hs_core PUBLIC ${CMAKE_DL_LIBS})
    endif()
endif()
