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
# Source: Microsoft's official NuGet package Microsoft.ML.OnnxRuntime (the GitHub
# release downloads are no longer reachable). The package is pinned by SHA-256;
# its win-x64 onnxruntime.dll is byte-identical to the former GitHub zip.
set(HS_ORT_NUGET_SHA256 "a9150bc2992cbbb6722070da9910e1ffa989a8bfc67bdd5bb8e745ca755641db")
set(HS_ORT_DIR "${HS_THIRD_PARTY_DIR}/onnxruntime" CACHE PATH "ONNX Runtime with include/ and lib/")

if(NOT EXISTS "${HS_ORT_DIR}/include/onnxruntime_c_api.h")
    if(WIN32)
        set(_ort_rid "win-x64")
    elseif(APPLE)
        set(_ort_rid "osx-arm64")
    else()
        set(_ort_rid "linux-x64")
    endif()
    set(_ort_pkg "${CMAKE_BINARY_DIR}/_deps/microsoft.ml.onnxruntime.${HS_ORT_VERSION}.nupkg")
    set(_ort_tmp "${CMAKE_BINARY_DIR}/_deps/onnxruntime_nupkg")
    set(HS_ORT_DIR "${CMAKE_BINARY_DIR}/_deps/onnxruntime" CACHE PATH "" FORCE)
    message(STATUS "Fetching ONNX Runtime ${HS_ORT_VERSION} (NuGet, ${_ort_rid})")
    file(DOWNLOAD
        "https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/${HS_ORT_VERSION}/microsoft.ml.onnxruntime.${HS_ORT_VERSION}.nupkg"
        "${_ort_pkg}"
        EXPECTED_HASH SHA256=${HS_ORT_NUGET_SHA256}
        SHOW_PROGRESS)
    file(REMOVE_RECURSE "${_ort_tmp}")
    file(ARCHIVE_EXTRACT INPUT "${_ort_pkg}" DESTINATION "${_ort_tmp}"
         PATTERNS "build/native/include/*" "runtimes/${_ort_rid}/native/*" "LICENSE" "ThirdPartyNotices.txt")
    file(MAKE_DIRECTORY "${HS_ORT_DIR}/include" "${HS_ORT_DIR}/lib")
    file(GLOB _ort_headers "${_ort_tmp}/build/native/include/*")
    file(COPY ${_ort_headers} DESTINATION "${HS_ORT_DIR}/include")
    file(GLOB _ort_libs "${_ort_tmp}/runtimes/${_ort_rid}/native/*")
    file(COPY ${_ort_libs} DESTINATION "${HS_ORT_DIR}/lib")
    file(COPY "${_ort_tmp}/LICENSE" "${_ort_tmp}/ThirdPartyNotices.txt" DESTINATION "${HS_ORT_DIR}")
endif()

set(HS_ORT_INCLUDE_DIR "${HS_ORT_DIR}/include")
if(WIN32)
    set(HS_ORT_SHARED_LIB "${HS_ORT_DIR}/lib/onnxruntime.dll")
    set(HS_ORT_RUNTIME_NAME "onnxruntime.dll")
elseif(APPLE)
    file(GLOB _ort_dylibs "${HS_ORT_DIR}/lib/libonnxruntime*.dylib")
    list(GET _ort_dylibs 0 HS_ORT_SHARED_LIB)
    set(HS_ORT_RUNTIME_NAME "libonnxruntime.dylib")
else()
    file(GLOB _ort_sos "${HS_ORT_DIR}/lib/libonnxruntime.so*")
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

# --- Layer separation model (Spleeter 5 stems, MIT) ---------------------------
# About 54 MB (large layers 8-bit, small ones 16-bit), so it is not in git: scripts/fetch-deps.ps1
# downloads it from this repository's "models-2" release, or tools/python/convert_spleeter.py
# (weights "int8") rebuilds it from Deezer's checkpoint.
# It is installed as a separate file (installer component "Layer separation"), not embedded.
set(HS_SEPARATION_MODEL_FILE "${CMAKE_SOURCE_DIR}/models/spleeter-5stems.onnx")
set(HS_SEPARATION_MODEL_SHA256 "097277f91a9e5833bc80dff79152919c07ca62f3033245fc54baf49c1f248753")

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
