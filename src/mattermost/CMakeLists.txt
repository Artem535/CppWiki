# Mattermost native client PoC (issue #278): REST v4 + WebSocket, the transport part of the
# Rocket.Chat-like chat direction. cppwiki_app links it for the Chat rail mode; tests and the
# CLI harness also consume it directly.

add_library(cppwiki_mattermost STATIC
        mattermost_client.cc
        mattermost_client.h
)

target_include_directories(cppwiki_mattermost
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_mattermost
        PUBLIC
        Qt6::Core
        Qt6::Network
        Qt6::WebSockets
)

cppwiki_apply_common_options(cppwiki_mattermost)

add_executable(cppwiki_chat_harness
        harness/main.cc
)

target_include_directories(cppwiki_chat_harness
        PRIVATE
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_chat_harness
        PRIVATE
        cppwiki_mattermost
        Qt6::Core
        Qt6::Network
        Qt6::WebSockets
)

set_target_properties(cppwiki_chat_harness PROPERTIES
        OUTPUT_NAME "cppwiki-chat"
)

cppwiki_apply_common_options(cppwiki_chat_harness)
