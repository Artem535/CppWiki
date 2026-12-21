# Mail plugin (issue #295/#307): web Mail rail view over the calendar domain, the local
# libical-backed invitation outbox and EWS transport.

add_library(cppwiki_plugin_mail STATIC
        mail_plugin.cc
        mail_plugin.h
        mail_web_bridge.cc
        mail_web_bridge.h
)

target_include_directories(cppwiki_plugin_mail
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_plugin_mail
        PUBLIC
        cppwiki_mail
        cppwiki_calendar
        cppwiki_plugins
        cppwiki_plugins_web
        cppwiki_document
        Qt6::Widgets
)

cppwiki_apply_common_options(cppwiki_plugin_mail)
