cmake_minimum_required(VERSION 3.24)

if (NOT DEFINED CMAKE_TOOLCHAIN_FILE AND DEFINED ENV{VCPKG_ROOT})
    set(CMAKE_TOOLCHAIN_FILE
            "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake"
            CACHE STRING "Vcpkg toolchain file"
    )
endif ()

project(
        CppWiki
        VERSION 0.1.0
        DESCRIPTION "Desktop-first offline-first wiki platform"
        LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(CPPWIKI_BUILD_TESTS "Build CppWiki tests" ON)
option(CPPWIKI_BUILD_SERVER "Build CppWiki userver server" ON)
option(CPPWIKI_BUILD_DESKTOP_APP "Build CppWiki Qt desktop application" ON)
option(CPPWIKI_BUILD_ADMIN_CLI "Build the cppwiki-admin ftxui CLI" ON)
option(CPPWIKI_ENABLE_CLANG_TIDY "Enable clang-tidy when available" OFF)
option(CPPWIKI_ENABLE_CBLITE_STORAGE "Enable Couchbase Lite storage adapter" OFF)
option(
        CPPWIKI_ENABLE_MATRIX
        "Build the native Matrix chat page with libQuotient (requires an installed QuotientQt6 package)"
        OFF
)
option(
        CPPWIKI_ENABLE_TRANSCRIPTION
        "Build local meeting transcription (sherpa-onnx + GigaAM/Silero models)"
        ON
)
option(
        CPPWIKI_ENABLE_CALL_SERVICE
        "Build the meeting call capture/transport service plugin and CLI harness"
        ON
)
option(
        CPPWIKI_BUILD_EDITOR_BUNDLE_WITH_APP
        "Build the frontend editor bundle before building the desktop app"
        OFF
)

include(cmake/ProjectOptions.cmake)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(FetchContent)
# sherpa-onnx + pinned GigaAM/Silero model files for the transcription core (issue #240).
# Only the desktop app and the tests can consume it, so a server-only configure never pays
# the sherpa-onnx fetch; the file early-returns when CPPWIKI_ENABLE_TRANSCRIPTION is OFF.
if (CPPWIKI_ENABLE_TRANSCRIPTION AND (CPPWIKI_BUILD_DESKTOP_APP OR CPPWIKI_BUILD_TESTS))
    include(cmake/Transcription.cmake)
endif ()

find_package(reflectcpp CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)

if (CPPWIKI_BUILD_ADMIN_CLI)
    # cpr wraps libcurl with a modern, requests-like C++ API (cpr::Get/Post,
    # cpr::Header, cpr::Timeout) and no manual curl_easy_*/curl_slist_*
    # calls. CPR_USE_SYSTEM_CURL keeps it linking against the system libcurl
    # (matching this repo's existing `find_package(CURL REQUIRED)` usage)
    # rather than vendoring its own copy.
    set(CPR_USE_SYSTEM_CURL ON CACHE BOOL "Use system libcurl for cpr" FORCE)
    set(CPR_BUILD_TESTS OFF CACHE BOOL "Disable cpr tests" FORCE)
    FetchContent_Declare(
            cpr
            GIT_REPOSITORY https://github.com/libcpr/cpr.git
            GIT_TAG 1.11.2
            GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(cpr)

    set(FTXUI_BUILD_DOCS OFF CACHE BOOL "Disable ftxui docs" FORCE)
    set(FTXUI_BUILD_EXAMPLES OFF CACHE BOOL "Disable ftxui examples" FORCE)
    set(FTXUI_BUILD_TESTS OFF CACHE BOOL "Disable ftxui tests" FORCE)
    set(FTXUI_ENABLE_INSTALL OFF CACHE BOOL "Disable ftxui install rules" FORCE)
    FetchContent_Declare(
            ftxui
            GIT_REPOSITORY https://github.com/ArthurSonzogni/ftxui.git
            GIT_TAG v5.0.0
            GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(ftxui)

    # hrantzsch/keychain wraps the native OS secret store (libsecret on Linux,
    # Keychain Services on macOS, Credential Manager on Windows) without
    # requiring any Qt linkage, unlike qtkeychain below — a better fit for
    # keeping the admin CLI Qt-GUI-free. On Linux it depends on GLib 2.0 and
    # libsecret-1 (already required by qtkeychain's libsecret backend).
    set(BUILD_TESTS OFF CACHE BOOL "Disable hrantzsch/keychain tests" FORCE)
    FetchContent_Declare(
            keychain
            GIT_REPOSITORY https://github.com/hrantzsch/keychain.git
            GIT_TAG v1.3.1
            GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(keychain)
endif ()

if (CPPWIKI_BUILD_DESKTOP_APP OR CPPWIKI_BUILD_TESTS)
    set(CPPWIKI_QT_COMPONENTS
            Core DBus Gui NetworkAuth Widgets WebChannel WebEngineWidgets Svg Qml Quick QuickWidgets
            WebSockets
    )
    set(CPPWIKI_QT_MIN_VERSION 6.5)
    if (CPPWIKI_ENABLE_MATRIX)
        # libQuotient 0.10 requires Qt 6.8+; its package also asks for Sql and Test.
        list(APPEND CPPWIKI_QT_COMPONENTS Sql Test)
        set(CPPWIKI_QT_MIN_VERSION 6.8)
    endif ()
    find_package(Qt6 ${CPPWIKI_QT_MIN_VERSION} REQUIRED COMPONENTS ${CPPWIKI_QT_COMPONENTS})
    if (CPPWIKI_ENABLE_MATRIX AND Qt6Core_VERSION VERSION_GREATER_EQUAL 6.10)
        # libQuotient requires Qt Core private headers on Qt 6.10+.
        find_package(Qt6 REQUIRED COMPONENTS CorePrivate)
    endif ()
endif ()

# Meeting call capture/transport service plugin (issue #248): Qt Multimedia capture, LiveKit
# transport and the sherpa-onnx engine factory. Requires transcription, so the include skips
# itself with a status message when transcription is off.
if (CPPWIKI_ENABLE_CALL_SERVICE AND (CPPWIKI_BUILD_DESKTOP_APP OR CPPWIKI_BUILD_TESTS))
    include(cmake/CallService.cmake)
endif ()

if (CPPWIKI_BUILD_DESKTOP_APP)
    set(BUILD_WITH_QT6 ON CACHE BOOL "Build qtkeychain with Qt 6" FORCE)
    set(BUILD_TEST_APPLICATION OFF CACHE BOOL "Disable qtkeychain test app" FORCE)
    set(BUILD_TRANSLATIONS OFF CACHE BOOL "Disable qtkeychain translations" FORCE)
    set(LIBSECRET_SUPPORT ON CACHE BOOL "Enable qtkeychain libsecret backend" FORCE)
    FetchContent_Declare(
            qtkeychain
            GIT_REPOSITORY https://github.com/frankosterfeld/qtkeychain.git
            GIT_TAG 0.16.0
            GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(qtkeychain)

    if (CPPWIKI_ENABLE_MATRIX)
        # libQuotient's package calls find_package(Qt6Keychain); the FetchContent build already
        # provides the qt6keychain target, so point the package lookup at a small shim config
        # instead of requiring a separately installed QtKeychain.
        set(Qt6Keychain_DIR "${CMAKE_SOURCE_DIR}/cmake/qtkeychain-shim")
    endif ()

    if (WIN32)
        # windeployqt's own isQtModule() heuristic (qtbase src/tools/windeployqt/main.cpp)
        # treats any DLL name starting with "Qt" + a digit equal to QT_VERSION_MAJOR as a
        # genuine Qt-shipped module, and only looks for it inside the Qt SDK's own bin
        # directory. qt6keychain.dll accidentally matches "Qt6*", so windeployqt misclassifies
        # it and fails with "Unable to find dependent libraries ... Cannot open
        # '$QT_ROOT_DIR/bin/qt6keychain.dll'" even though the real file sits right next to the
        # exe. Rename the build output only (not the CMake target name -- target_link_libraries()
        # elsewhere still refers to the `qt6keychain` target) to sidestep the collision.
        set_target_properties(qt6keychain PROPERTIES OUTPUT_NAME "cppwiki-qtkeychain")
    endif ()
endif ()

if (CPPWIKI_ENABLE_MATRIX)
    # Opt-in native Matrix chat transport. The package and its Rust crypto library are
    # expected to be installed by the developer/CI; see the libQuotient build spike note.
    find_package(QuotientQt6 CONFIG REQUIRED)
    message(STATUS "Matrix chat enabled: using libQuotient at ${QuotientQt6_DIR}")
endif ()

if (CPPWIKI_BUILD_DESKTOP_APP OR CPPWIKI_BUILD_TESTS)
    # KDGantt (issue #113/#119): a native Qt model/view Gantt widget, meant to replace the
    # web-based (SVAR react-gantt) Gantt tab in the Project board document kind. KDGantt hasn't
    # shipped as its own repo since ~2016 (github.com/KDE/kdgantt2 is stale and Qt5-only); the
    # actively maintained, Qt6-capable source lives inside KDAB's KDChart repo under src/KDGantt,
    # built into the same `kdchart` library target as the charting code. Verified by reading the
    # actual SPDX headers in the fetched source (e.g. src/KDGantt/kdganttglobal.h) rather than
    # trusting the historical "KDGantt is LGPL" assumption: as of KDChart 3.0.0 the whole repo,
    # KDGantt included, is MIT-licensed (see the fetched LICENSES/MIT.txt).
    #
    # Vendored as a git submodule under third_party/KDChart (pinned to the real upstream
    # kdchart-3.0.0 tag, same as third_party/qlementine) so we can patch/rebase locally and trace
    # through the KDGantt source when debugging rendering issues (see #119).
    #
    # third_party/kdchart-cppwiki-fixes.patch carries local fixes for real defects found in
    # upstream KDGantt while investigating #119's "laggy"/"couldn't find the tasks" reports:
    #   - GraphicsItem::updateItem() hides an item for an invalid/TypeMulti index but never
    #     shows it again once the index becomes valid -- a task could stay invisible forever.
    #   - TreeViewRowController::isRowVisible() relied on QTreeView::visualRect(), which is
    #     empty until the tree has actually been laid out (e.g. LoadFromJson() called before
    #     the widget is shown); GraphicsView::updateScene()'s row-walk loop stops at the first
    #     row isRowVisible() reports as invisible, so most/all tasks silently never got a
    #     GraphicsItem at all.
    #   - GraphicsView::updateSceneRect() unconditionally invalidated the whole background
    #     layer on every call (including on every splitter-resize event), forcing a full
    #     background repaint mid-drag -- the panel-resize stutter reported on #119.
    #   - Minor: drop DeviceCoordinateCache thrashing and defer constraint-arrow updates until
    #     drag release, and a null check in View::ensureVisible().
    # Kept as a plain patch file (same convention as ../cblite-compatibility.patch) rather than
    # a submodule-local commit, since the submodule tracks the real KDAB/KDChart remote and a
    # local-only commit there wouldn't be fetchable by other clones.
    find_package(Git REQUIRED)
    execute_process(
            COMMAND ${GIT_EXECUTABLE} apply --check --reverse
                    ${CMAKE_SOURCE_DIR}/third_party/kdchart-cppwiki-fixes.patch
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/third_party/KDChart
            RESULT_VARIABLE CPPWIKI_KDCHART_PATCH_ALREADY_APPLIED
            OUTPUT_QUIET
            ERROR_QUIET
    )
    if (NOT CPPWIKI_KDCHART_PATCH_ALREADY_APPLIED EQUAL 0)
        message(STATUS "Applying local KDChart/KDGantt fixes (third_party/kdchart-cppwiki-fixes.patch)")
        execute_process(
                COMMAND ${GIT_EXECUTABLE} apply
                        ${CMAKE_SOURCE_DIR}/third_party/kdchart-cppwiki-fixes.patch
                WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/third_party/KDChart
                RESULT_VARIABLE CPPWIKI_KDCHART_PATCH_RESULT
        )
        if (NOT CPPWIKI_KDCHART_PATCH_RESULT EQUAL 0)
            message(FATAL_ERROR
                    "Failed to apply third_party/kdchart-cppwiki-fixes.patch to third_party/KDChart")
        endif ()
    endif ()

    set(KDChart_QT6 ON CACHE BOOL "Build KDChart/KDGantt against Qt6" FORCE)
    set(KDChart_STATIC OFF CACHE BOOL "Build KDChart/KDGantt as a shared library" FORCE)
    set(KDChart_TESTS OFF CACHE BOOL "Disable KDChart/KDGantt's own test suite" FORCE)
    set(KDChart_EXAMPLES OFF CACHE BOOL "Disable KDChart/KDGantt's own examples" FORCE)
    set(KDChart_DOCS OFF CACHE BOOL "Disable KDChart/KDGantt API docs" FORCE)
    add_subdirectory(third_party/KDChart)
endif ()

if (CPPWIKI_BUILD_DESKTOP_APP OR CPPWIKI_BUILD_TESTS)
    # TextFoundryEngine (issue #202): the Block/Composition/BlockRef/Renderer model a Context
    # Pack is built on top of -- see ADR-019's follow-up decision recorded on #202. Its default
    # ObjectBox-backed repository is turned off here: CppWiki already has one storage stack
    # (LocalDocumentRepository -> File/CBLite) and Context Pack persistence goes through that
    # same interface, not a second embedded database. textfoundry_core (the plain Block/
    # Composition/Renderer logic, no storage) has no ObjectBox dependency at all once this flag
    # is off -- see TextFoundryEngine's own CMakeLists.txt, split for exactly this purpose as of
    # v0.2.0.
    set(TEXTFOUNDRY_ENGINE_BUILD_OBJECTBOX_STORE OFF CACHE BOOL
            "Disable TextFoundryEngine's ObjectBox-backed repository; CppWiki persists Context Pack data through its own LocalDocumentRepository instead" FORCE)
    set(TEXTFOUNDRY_ENGINE_BUILD_TESTS OFF CACHE BOOL
            "Disable TextFoundryEngine's own test suite (pulls in doctest, which CppWiki doesn't otherwise depend on)" FORCE)
    FetchContent_Declare(
            textfoundry_engine
            GIT_REPOSITORY https://github.com/Artem535/TextFoundryEngine.git
            GIT_TAG v0.2.1
            GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(textfoundry_engine)
    if (NOT TEXTFOUNDRY_ENGINE_BUILD_OBJECTBOX_STORE)
        # v0.2.1 keeps Engine::FullInit() in the optional ObjectBox target while engine.cc.o
        # still calls it. A clean link may pull engine.cc.o for weak archive symbols and then
        # fail with an undefined FullInit(). CppWiki disables the store, so provide the
        # failing stub that makes the intent explicit.
        target_sources(textfoundry_core PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/src/knowledge/textfoundry_full_init_stub.cc
        )
    endif ()
endif ()

if (CPPWIKI_BUILD_SERVER)
    find_package(CLI11 CONFIG REQUIRED)
    find_package(OpenSSL REQUIRED)
    set(USERVER_FEATURE_CORE ON CACHE BOOL "" FORCE)
    set(USERVER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(USERVER_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
    set(USERVER_FEATURE_GRPC ON CACHE BOOL "" FORCE)
    set(USERVER_FEATURE_OTLP ON CACHE BOOL "" FORCE)
    set(USERVER_FEATURE_CHAOTIC ON CACHE BOOL "" FORCE)
    set(USERVER_FEATURE_STACKTRACE OFF CACHE BOOL "" FORCE)

    FetchContent_Declare(
            userver
            GIT_REPOSITORY https://github.com/userver-framework/userver.git
            GIT_TAG v3.0
            GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(userver)
endif ()

if (CPPWIKI_BUILD_DESKTOP_APP OR CPPWIKI_BUILD_TESTS)
    qt_standard_project_setup(REQUIRES 6.5)
endif ()

if (CPPWIKI_ENABLE_CBLITE_STORAGE)
    find_package(CBLite REQUIRED)
endif ()

if (CPPWIKI_BUILD_DESKTOP_APP)
    # third_party/qlementine-cppwiki-fixes.patch (same apply-if-needed convention as
    # kdchart-cppwiki-fixes.patch above): ComboboxItemViewFilter::eventFilter()'s ChildAdded
    # handler called _comboBox->view() to check which child was just added -- but view() lazily
    # constructs the QComboBox's popup container on first access, and calling it *from within* the
    # ChildAdded event fired by that very construction (before QComboBoxPrivate has cached the new
    # container) makes it construct another one, which fires ChildAdded again, recursing until the
    # stack overflows (SIGSEGV; hit in practice via a QComboBox created as a QTableView cell
    # editor -- see the Project board Table view's Status/Priority columns).
    find_package(Git REQUIRED)
    execute_process(
            COMMAND ${GIT_EXECUTABLE} apply --check --reverse
                    ${CMAKE_SOURCE_DIR}/third_party/qlementine-cppwiki-fixes.patch
            WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/third_party/qlementine
            RESULT_VARIABLE CPPWIKI_QLEMENTINE_PATCH_ALREADY_APPLIED
            OUTPUT_QUIET
            ERROR_QUIET
    )
    if (NOT CPPWIKI_QLEMENTINE_PATCH_ALREADY_APPLIED EQUAL 0)
        message(STATUS "Applying local qlementine fixes (third_party/qlementine-cppwiki-fixes.patch)")
        execute_process(
                COMMAND ${GIT_EXECUTABLE} apply
                        ${CMAKE_SOURCE_DIR}/third_party/qlementine-cppwiki-fixes.patch
                WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/third_party/qlementine
                RESULT_VARIABLE CPPWIKI_QLEMENTINE_PATCH_RESULT
        )
        if (NOT CPPWIKI_QLEMENTINE_PATCH_RESULT EQUAL 0)
            message(FATAL_ERROR
                    "Failed to apply third_party/qlementine-cppwiki-fixes.patch to third_party/qlementine")
        endif ()
    endif ()

    set(QLEMENTINE_SANDBOX OFF CACHE BOOL "Build qlementine sandbox" FORCE)
    set(QLEMENTINE_SHOWCASE OFF CACHE BOOL "Build qlementine showcase" FORCE)
    add_subdirectory(third_party/qlementine)
endif ()

if (CPPWIKI_BUILD_TESTS)
    enable_testing()
endif ()

add_subdirectory(src)

if (CPPWIKI_BUILD_TESTS)
    add_subdirectory(tests)
endif ()

if (CPPWIKI_BUILD_DESKTOP_APP OR CPPWIKI_BUILD_TESTS)
    add_subdirectory(benchmarks)
endif ()
