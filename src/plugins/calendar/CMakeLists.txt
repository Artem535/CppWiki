# Local calendar view plugin (issue #283/#307). Tier A: web month view over the calendar
# domain core plus the read-only native document viewers; document kinds stay generic kinds.

add_library(cppwiki_plugin_calendar STATIC
        calendar_document_viewer.cc
        calendar_document_viewer.h
        calendar_plugin.cc
        calendar_plugin.h
        calendar_web_bridge.cc
        calendar_web_bridge.h
)

target_include_directories(cppwiki_plugin_calendar
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_plugin_calendar
        PUBLIC
        cppwiki_calendar
        cppwiki_plugins
        cppwiki_plugins_web
        cppwiki_document
        Qt6::Widgets
)

cppwiki_apply_common_options(cppwiki_plugin_calendar)
