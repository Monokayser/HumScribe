cmake_minimum_required(VERSION 3.22)

project(HumScribe VERSION 1.3.0 LANGUAGES C CXX)

option(HS_BUILD_PLUGIN "Build the JUCE plugin (VST3 / Standalone / AU)" ON)
option(HS_BUILD_TESTS  "Build the engine test executables" ON)
option(HS_BUILD_TOOLS  "Build the hs_cli command line transcriber" ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# Static C runtime on Windows so the plugin itself needs no VC++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(Dependencies)

add_subdirectory(core)

if(HS_BUILD_TOOLS)
    add_subdirectory(tools/hs_cli)
endif()

if(HS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(HS_BUILD_PLUGIN)
    hs_require_juce()
    add_subdirectory(plugin)
endif()
