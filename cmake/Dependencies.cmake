# Locates (or downloads) third-party dependencies.
#
# Local development: run scripts/fetch-deps.ps1 once; everything is then found
# under third_party/ and models/ with no network access during configure.
# CI / fresh clones: anything missing is fetched with FetchContent.

include(FetchContent)

set(HS_JUCE_TAG "9.0.5")
set(HS_ORT_VERSION "1.32.0")
# Overridable so several checkouts (git worktrees) can share one download.
set(HS_THIRD_PARTY_DIR "${CMAKE_SOURCE_DIR}/third_party" CACHE PATH "Folder holding JUCE/ and onnxruntime/")

# --- ONNX Runtime (prebuilt, loaded dynamically at run time) ----------------
# Only the C API header is needed at build time; the engine opens the shared
# library itself, so there is no import library and no load-time dependency.
set(HS_ORT_DIR "${HS_THIRD_PARTY_DIR}/onnxruntime" CACHE PATH "Extracted ONNX Runtime package")

if(NOT EXISTS "${HS_ORT_DIR}/include/onnxruntime_c_api.h")
    if(WIN32)
        set(_ort_pkg "onnxruntime-win-x64-${HS_ORT_VERSION}.zip")
    elseif(APPLE)
        set(_ort_pkg "onnxruntime-osx-universal2-${HS_ORT_VERSION}.tgz")
    else()
        set(_ort_pkg "onnxruntime-linux-x64-${HS_ORT_VERSION}.tgz")
    endif()
    message(STATUS "Fetching ${_ort_pkg}")
    FetchContent_Declare(hs_onnxruntime
        URL "https://github.com/microsoft/onnxruntime/releases/download/v${HS_ORT_VERSION}/${_ort_pkg}"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(hs_onnxruntime)
    set(HS_ORT_DIR "${hs_onnxruntime_SOURCE_DIR}" CACHE PATH "" FORCE)
endif()

set(HS_ORT_INCLUDE_DIR "${HS_ORT_DIR}/include")
if(WIN32)
    set(HS_ORT_SHARED_LIB "${HS_ORT_DIR}/lib/onnxruntime.dll")
    set(HS_ORT_RUNTIME_NAME "onnxruntime.dll")
elseif(APPLE)
    file(GLOB _ort_dylibs "${HS_ORT_DIR}/lib/libonnxruntime.*.dylib")
    list(GET _ort_dylibs 0 HS_ORT_SHARED_LIB)
    set(HS_ORT_RUNTIME_NAME "libonnxruntime.dylib")
else()
    file(GLOB _ort_sos "${HS_ORT_DIR}/lib/libonnxruntime.so.*")
    list(GET _ort_sos 0 HS_ORT_SHARED_LIB)
    set(HS_ORT_RUNTIME_NAME "libonnxruntime.so")
endif()
message(STATUS "ONNX Runtime: ${HS_ORT_SHARED_LIB}")

# --- Basic Pitch model ------------------------------------------------------
set(HS_MODEL_FILE "${CMAKE_SOURCE_DIR}/models/nmp.onnx")
if(NOT EXISTS "${HS_MODEL_FILE}")
    message(STATUS "Fetching Basic Pitch model")
    file(DOWNLOAD
        "https://raw.githubusercontent.com/spotify/basic-pitch/main/basic_pitch/saved_models/icassp_2022/nmp.onnx"
        "${HS_MODEL_FILE}"
        EXPECTED_HASH SHA256=2c3c1d144bfa61ad236e92e169c13535c880469a12a047d4e73451f2c059a0ec)
endif()

# --- JUCE (only when the plugin is built) -----------------------------------
function(hs_require_juce)
    if(EXISTS "${HS_THIRD_PARTY_DIR}/JUCE/CMakeLists.txt")
        add_subdirectory("${HS_THIRD_PARTY_DIR}/JUCE" "${CMAKE_BINARY_DIR}/JUCE" EXCLUDE_FROM_ALL)
    else()
        message(STATUS "Fetching JUCE ${HS_JUCE_TAG}")
        FetchContent_Declare(JUCE
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG ${HS_JUCE_TAG}
            GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(JUCE)
    endif()
endfunction()
