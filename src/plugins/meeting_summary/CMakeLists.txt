# Meeting summary service plugin (issue #250). The platform supplies the model engine factory;
# the plugin consumes call events and attaches complete summaries through MeetingRecorder.

add_library(cppwiki_plugin_meeting_summary STATIC
        meeting_summary_plugin.cc
        meeting_summary_plugin.h
)

target_include_directories(cppwiki_plugin_meeting_summary
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_plugin_meeting_summary
        PUBLIC
        cppwiki_plugins
        cppwiki_meeting
        cppwiki_prompter
)

cppwiki_apply_common_options(cppwiki_plugin_meeting_summary)
