# Wiki full-text search as the first search-provider plugin (issue #247). It uses only the
# scoped DocumentAccess facade and the host event/UI services; no repository/network/filesystem.

add_library(cppwiki_plugin_search_fts STATIC
        wiki_fts_plugin.cc
        wiki_fts_plugin.h
)

target_include_directories(cppwiki_plugin_search_fts
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_plugin_search_fts
        PUBLIC
        cppwiki_plugins
)

cppwiki_apply_common_options(cppwiki_plugin_search_fts)
