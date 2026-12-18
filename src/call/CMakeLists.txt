# Meeting call service (issue #248, W1 step 2 of #242). The core target owns the engine/transport
# contract and has no Qt or LiveKit dependency, so its tests run with fake capture/transport and
# the real transcription engine. Qt capture, LiveKit transport, the sherpa factory and the plugin
# are separate narrow targets.

add_library(cppwiki_call STATIC
        audio_capture.h
        audio_chunker.cc
        audio_chunker.h
        audio_utils.h
        call_events.h
        call_service.cc
        call_service.h
        call_transport.h
        call_types.h
)

target_include_directories(cppwiki_call
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_call
        PUBLIC
        cppwiki_transcription
)

cppwiki_apply_common_options(cppwiki_call)

add_library(cppwiki_call_qt STATIC
        qt_audio_capture.cc
        qt_audio_capture.h
)

target_include_directories(cppwiki_call_qt
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_call_qt
        PUBLIC
        cppwiki_call
        Qt6::Multimedia
)

cppwiki_apply_common_options(cppwiki_call_qt)

add_library(cppwiki_call_livekit STATIC
        livekit_call_transport.cc
        livekit_call_transport.h
)

target_include_directories(cppwiki_call_livekit
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_directories(cppwiki_call_livekit
        PUBLIC
        ${CPPWIKI_LIVEKIT_LIB_DIR}
)

target_link_libraries(cppwiki_call_livekit
        PUBLIC
        cppwiki_call
        LiveKit::livekit
)

if (UNIX AND NOT APPLE)
    target_link_libraries(cppwiki_call_livekit PUBLIC "${CPPWIKI_LIVEKIT_CURL_SHARED_LIBRARY}")
endif ()

cppwiki_apply_common_options(cppwiki_call_livekit)

add_library(cppwiki_call_sherpa STATIC
        sherpa_engine_factory.cc
        sherpa_engine_factory.h
)

target_include_directories(cppwiki_call_sherpa
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_call_sherpa
        PUBLIC
        cppwiki_call
        cppwiki_transcription_sherpa
)

cppwiki_apply_common_options(cppwiki_call_sherpa)

add_library(cppwiki_call_service_plugin STATIC
        ${CMAKE_SOURCE_DIR}/src/plugins/call_service/call_service_plugin.cc
        ${CMAKE_SOURCE_DIR}/src/plugins/call_service/call_service_plugin.h
)

target_include_directories(cppwiki_call_service_plugin
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_call_service_plugin
        PUBLIC
        cppwiki_call
        cppwiki_plugins
        Qt6::Core
)

cppwiki_apply_common_options(cppwiki_call_service_plugin)

add_library(cppwiki_call_runtime STATIC
        call_service_runtime.cc
        call_service_runtime.h
)

target_include_directories(cppwiki_call_runtime
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_call_runtime
        PUBLIC
        cppwiki_call_service_plugin
        cppwiki_call_qt
        cppwiki_call_livekit
        cppwiki_call_sherpa
)

cppwiki_apply_common_options(cppwiki_call_runtime)

add_executable(cppwiki_call_harness
        harness/main.cc
)

target_include_directories(cppwiki_call_harness
        PRIVATE
        ${CMAKE_SOURCE_DIR}/src
)

target_sources(cppwiki_call_harness
        PRIVATE
        ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
        ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
        ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
        ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
        ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.cc
        ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.h
        ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)

target_link_libraries(cppwiki_call_harness
        PRIVATE
        cppwiki_call_runtime
        cppwiki_call_service_plugin
        cppwiki_meeting
        cppwiki_plugins
        Qt6::Core
        spdlog::spdlog
)

set_target_properties(cppwiki_call_harness PROPERTIES
        OUTPUT_NAME "cppwiki-call"
        BUILD_RPATH "${CMAKE_BINARY_DIR}/lib;${CPPWIKI_ONNXRUNTIME_LIB_DIR};${CPPWIKI_LIVEKIT_LIB_DIR}"
)

cppwiki_apply_common_options(cppwiki_call_harness)
