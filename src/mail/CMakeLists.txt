# Provider-neutral mail core (issue #295): libical invitations and the plugin-data outbox. The
# EWS transport is a separate next slice and will consume this outbox.

find_package(LibIcal CONFIG REQUIRED)

add_library(cppwiki_mail STATIC
        mail_invitation.cc
        mail_invitation.h
        mail_outbox.cc
        mail_outbox.h
        ews_calendar_sync.cc
        ews_calendar_sync.h
        ews_mailbox.cc
        ews_mailbox.h
        ews_transport.cc
        ews_transport.h
)

target_include_directories(cppwiki_mail
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_mail
        PUBLIC
        cppwiki_calendar
        cppwiki_document
        cppwiki_ews
        Qt6::Core
        ical
)

cppwiki_apply_common_options(cppwiki_mail)
