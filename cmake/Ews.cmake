# EWS transport dependency (issue #300). ews-cpp is header-only and not in vcpkg; pin the commit
# and expose a small interface target. The upstream CMake project is configured with examples and
# tests off; its global feature-check definitions are mirrored on the interface target because
# they are not propagated out of the FetchContent subdirectory.
include(FetchContent)

set(GENERATE_EXAMPLES OFF CACHE BOOL "Disable ews-cpp examples" FORCE)
set(GENERATE_TESTS OFF CACHE BOOL "Disable ews-cpp tests" FORCE)

FetchContent_Declare(
        ews_cpp
        GIT_REPOSITORY https://github.com/otris/ews-cpp.git
        GIT_TAG 670a98cdbed6e35a3084fc966cf6e152570d52b7
        GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(ews_cpp)

find_package(CURL CONFIG REQUIRED)

add_library(cppwiki_ews INTERFACE)
target_include_directories(cppwiki_ews SYSTEM INTERFACE ${ews_cpp_SOURCE_DIR}/include)
target_link_libraries(cppwiki_ews INTERFACE CURL::libcurl)
target_compile_definitions(cppwiki_ews INTERFACE
        EWS_HAS_OPTIONAL
        EWS_HAS_NOEXCEPT_SPECIFIER
        EWS_HAS_MAKE_UNIQUE
        EWS_HAS_TYPE_ALIAS
        EWS_HAS_DEFAULT_TEMPLATE_ARGS_FOR_FUNCTIONS
        EWS_HAS_THREAD_LOCAL_STORAGE
        EWS_HAS_DEFAULT_AND_DELETE
        EWS_HAS_VARIADIC_TEMPLATES
        EWS_HAS_NON_BUGGY_TYPE_TRAITS
        EWS_HAS_CXX17_STATIC_ASSERT
        EWS_HAS_ROBUST_NONMODIFYING_SEQ_OPS
        EWS_HAS_INITIALIZER_LISTS
        EWS_HAS_VARIANT
        EWS_HAS_FILESYSTEM_HEADER
)
