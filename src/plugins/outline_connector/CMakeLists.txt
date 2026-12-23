# Outline connector plugin (issue #252). Tier A connector using only host facades; it writes
# read-only markdownPage documents and keeps its sync cursor in plugin-data.

add_library(cppwiki_plugin_outline_connector STATIC
        outline_connector_plugin.cc
        outline_connector_plugin.h
)

target_include_directories(cppwiki_plugin_outline_connector
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_plugin_outline_connector
        PUBLIC
        cppwiki_plugins
        cppwiki_document
)

cppwiki_apply_common_options(cppwiki_plugin_outline_connector)
