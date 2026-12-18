# Meeting call capture/transport service plugin (issue #248): Qt Multimedia microphone capture,
# the audio-only LiveKit call transport and the sherpa-onnx transcription engine. Included only
# when CPPWIKI_ENABLE_CALL_SERVICE is on together with transcription and a desktop/test build.

if (NOT CPPWIKI_ENABLE_CALL_SERVICE)
    return()
endif ()
if (NOT CPPWIKI_ENABLE_TRANSCRIPTION)
    message(STATUS "CPPWIKI_ENABLE_CALL_SERVICE requires transcription; skipping the call service")
    return()
endif ()

find_package(Qt6 REQUIRED COMPONENTS Multimedia)

include(LiveKitSDK)
set(CPPWIKI_LIVEKIT_SDK_VERSION "1.12.0" CACHE STRING "LiveKit C++ SDK version")

# Pinned hashes for LIVEKIT_SDK_VERSION, verified by downloading the release archive. Only
# linux-x64 is pinned so far, as in the Sessio source tree; other triples build with the
# livekit_sdk_setup() warning until their hashes are confirmed.
set(_cppwiki_livekit_sha256_linux-x64 "d7aec81b1c16df494f36bfc612dc2d52fd9c22f03340b8db90e9ad942a207730")
if (WIN32)
    set(_cppwiki_livekit_os "windows")
elseif (APPLE)
    set(_cppwiki_livekit_os "macos")
else ()
    set(_cppwiki_livekit_os "linux")
endif ()
set(_cppwiki_livekit_arch "${CMAKE_HOST_SYSTEM_PROCESSOR}")
if (_cppwiki_livekit_arch MATCHES "^(x86_64|amd64|AMD64)$")
    set(_cppwiki_livekit_arch "x64")
elseif (_cppwiki_livekit_arch MATCHES "^(arm64|aarch64|ARM64)$")
    set(_cppwiki_livekit_arch "arm64")
endif ()
set(_cppwiki_livekit_sha256 "${_cppwiki_livekit_sha256_${_cppwiki_livekit_os}-${_cppwiki_livekit_arch}}")

livekit_sdk_setup(
        VERSION "${CPPWIKI_LIVEKIT_SDK_VERSION}"
        SDK_DIR "${CMAKE_BINARY_DIR}/_deps/livekit-sdk"
        SHA256 "${_cppwiki_livekit_sha256}"
)
find_package(LiveKit CONFIG REQUIRED)

get_filename_component(_cppwiki_livekit_cmake_dir "${LiveKit_DIR}" DIRECTORY)
get_filename_component(_cppwiki_livekit_lib_dir "${_cppwiki_livekit_cmake_dir}" DIRECTORY)
set(CPPWIKI_LIVEKIT_LIB_DIR "${_cppwiki_livekit_lib_dir}" CACHE INTERNAL "LiveKit SDK lib directory")

if (UNIX AND NOT APPLE)
    # The prebuilt Linux LiveKit SDK dynamically requires the versioned CURL_OPENSSL_4 symbols
    # of a companion libcurl.so.4. Some current distributions export unversioned curl symbols and
    # vcpkg ships a static archive, so pick a compatible shared library explicitly. Override with
    # -DCPPWIKI_LIVEKIT_CURL_SHARED_LIBRARY=/path/to/libcurl.so.4 when the default search misses.
    if (NOT CPPWIKI_LIVEKIT_CURL_SHARED_LIBRARY)
        find_program(CPPWIKI_LIVEKIT_NM NAMES nm llvm-nm)
        foreach (_cppwiki_curl_dir
                "$ENV{HOME}/.local/share/sessio-dev/curl"
                /usr/lib64
                /usr/lib
                /usr/lib/x86_64-linux-gnu
                /usr/lib/aarch64-linux-gnu
                /lib64
                /lib)
            if (EXISTS "${_cppwiki_curl_dir}/libcurl.so.4" AND CPPWIKI_LIVEKIT_NM)
                execute_process(
                        COMMAND "${CPPWIKI_LIVEKIT_NM}" -D --defined-only
                                "${_cppwiki_curl_dir}/libcurl.so.4"
                        OUTPUT_VARIABLE _cppwiki_curl_symbols
                        ERROR_QUIET
                )
                if (_cppwiki_curl_symbols MATCHES "CURL_OPENSSL_4")
                    set(CPPWIKI_LIVEKIT_CURL_SHARED_LIBRARY
                            "${_cppwiki_curl_dir}/libcurl.so.4"
                            CACHE FILEPATH "libcurl shared library compatible with the LiveKit SDK"
                    )
                    break()
                endif ()
            endif ()
        endforeach ()
    endif ()
    if (NOT CPPWIKI_LIVEKIT_CURL_SHARED_LIBRARY)
        message(FATAL_ERROR
                "No libcurl.so.4 exporting CURL_OPENSSL_4 symbols was found for the prebuilt "
                "LiveKit SDK. Set -DCPPWIKI_LIVEKIT_CURL_SHARED_LIBRARY=/path/to/libcurl.so.4.")
    endif ()
endif ()
