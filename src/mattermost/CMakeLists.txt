# Mattermost native client PoC (issue #278): REST v4 + WebSocket, the transport part of the
# Rocket.Chat-like chat direction. Not linked into cppwiki_app yet -- tests consume it until a
# chat surface/plugin wiring lands.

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
