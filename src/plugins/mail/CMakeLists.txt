# Mail plugin core (issue #295): native Mail rail view over the calendar domain and the local
# libical-backed invitation outbox.

add_library(cppwiki_plugin_mail STATIC
        mail_dialogs.cc
        mail_dialogs.h
        mail_plugin.cc
        mail_plugin.h
        mail_view.cc
        mail_view.h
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
        cppwiki_document
        Qt6::Widgets
)

cppwiki_apply_common_options(cppwiki_plugin_mail)
