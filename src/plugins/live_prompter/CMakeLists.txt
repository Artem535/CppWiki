# Live-prompter view plugin (issue #250). It renders its native side panel and subscribes to
# transcript events with an explicit bounded queue/backpressure policy.

add_library(cppwiki_plugin_live_prompter STATIC
        live_prompter_plugin.cc
        live_prompter_plugin.h
        prompter_panel.cc
        prompter_panel.h
)

target_include_directories(cppwiki_plugin_live_prompter
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_plugin_live_prompter
        PUBLIC
        cppwiki_plugins
        cppwiki_prompter
        Qt6::Widgets
)

cppwiki_apply_common_options(cppwiki_plugin_live_prompter)
