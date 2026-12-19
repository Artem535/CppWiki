# Meeting summary and live-prompter pipelines ported from Sessio (issue #250). The core is
# engine-agnostic: tests and plugins inject a scripted/real PrompterEngine.

add_library(cppwiki_prompter STATIC
        live_points_pipeline.cc
        live_points_pipeline.h
        notes_common.cc
        notes_common.h
        prompts.cc
        prompts.h
        prompter_engine.h
        prompter_pipeline.cc
        prompter_pipeline.h
        cloud_engine.cc
        cloud_engine.h
        generation_runner.cc
        generation_runner.h
        summary_pipeline.cc
        summary_pipeline.h
)

target_include_directories(cppwiki_prompter
        PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_prompter
        PUBLIC
        Qt6::Core
        PRIVATE
        Qt6::Network
        reflectcpp::reflectcpp
)

cppwiki_apply_common_options(cppwiki_prompter)
