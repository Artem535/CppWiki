# Headless calendar domain logic (issue #283): recurrence expansion, series-aware edits and
# contact CRUD over the platform IDocumentAccess facade. The native calendar view is the
# separate cppwiki_plugin_calendar target.

add_library(cppwiki_calendar STATIC
        calendar_recurrence.cc
        calendar_recurrence.h
        calendar_service.cc
        calendar_service.h
)

target_include_directories(cppwiki_calendar
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_calendar
        PUBLIC
        cppwiki_document
        cppwiki_plugins
        Qt6::Core
)

cppwiki_apply_common_options(cppwiki_calendar)
