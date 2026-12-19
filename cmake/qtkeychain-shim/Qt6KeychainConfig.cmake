# Package-config shim for libQuotient: CppWiki already builds QtKeychain through
# FetchContent and exposes the `qt6keychain` target. libQuotient's installed CMake package
# calls find_package(Qt6Keychain); point Qt6Keychain_DIR at this directory so that lookup
# resolves to the existing target instead of requiring a second installed QtKeychain.
#
# If this file is reached without the FetchContent target this is a configuration error:
# the Matrix option is only valid for desktop builds with QtKeychain fetched first.

if (NOT TARGET qt6keychain)
    set(Qt6Keychain_FOUND FALSE)
    set(Qt6Keychain_NOT_FOUND_MESSAGE
            "Qt6Keychain target is missing; CppWiki's FetchContent QtKeychain must be built before QuotientQt6 is found")
    return()
endif ()

set(Qt6Keychain_FOUND TRUE)
set(Qt6Keychain_VERSION "0.16.0")
set(QTKEYCHAIN_LIBRARIES qt6keychain)
if (NOT TARGET Qt6Keychain::Qt6Keychain)
    add_library(Qt6Keychain::Qt6Keychain ALIAS qt6keychain)
endif ()
