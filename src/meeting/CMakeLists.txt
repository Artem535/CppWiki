# Meeting document persistence (issue #249): turns call state/transcript events into a synced
# meeting document plus its typed properties. The kind and snapshot schema live in cppwiki_document.

add_library(cppwiki_meeting STATIC
        meeting_recorder.cc
        meeting_recorder.h
)

target_include_directories(cppwiki_meeting
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_meeting
        PUBLIC
        cppwiki_document
        cppwiki_plugins
        Qt6::Core
        spdlog::spdlog
)

cppwiki_apply_common_options(cppwiki_meeting)
