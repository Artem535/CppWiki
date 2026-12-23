add_executable(cppwiki_bridge_tests
  bridge/editor_bridge_test.cc
  ${CMAKE_SOURCE_DIR}/src/bridge/editor_bridge.cc
  ${CMAKE_SOURCE_DIR}/src/bridge/editor_bridge.h
  ${CMAKE_SOURCE_DIR}/src/auth/ai_api_key_store.cc
  ${CMAKE_SOURCE_DIR}/src/auth/ai_api_key_store.h
  ${CMAKE_SOURCE_DIR}/src/core/constants.h
  ${CMAKE_SOURCE_DIR}/src/core/qt_string.h
  ${CMAKE_SOURCE_DIR}/src/core/uuid.cc
  ${CMAKE_SOURCE_DIR}/src/core/uuid.h
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
)

target_include_directories(cppwiki_bridge_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_bridge_tests
  PRIVATE
    cppwiki_document
    Qt6::Core
    Qt6::Network
    Qt6::Widgets
    qt6keychain
    spdlog::spdlog
    reflectcpp::reflectcpp
)

cppwiki_apply_common_options(cppwiki_bridge_tests)

add_test(
  NAME cppwiki_bridge_tests
  COMMAND cppwiki_bridge_tests
)

add_executable(cppwiki_document_validator_tests
  document/document_validator_test.cc
)

target_include_directories(cppwiki_document_validator_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_document_validator_tests
  PRIVATE
    cppwiki_document
    Qt6::Core
    spdlog::spdlog
    reflectcpp::reflectcpp
)

cppwiki_apply_common_options(cppwiki_document_validator_tests)

add_test(
  NAME cppwiki_document_validator_tests
  COMMAND cppwiki_document_validator_tests
)

add_executable(cppwiki_plugins_tests
  plugins/plugin_host_test.cc
)

target_include_directories(cppwiki_plugins_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_plugins_tests
  PRIVATE
    Qt6::Core
    spdlog::spdlog
    cppwiki_plugins
)

cppwiki_apply_common_options(cppwiki_plugins_tests)

add_test(
  NAME cppwiki_plugins_tests
  COMMAND cppwiki_plugins_tests
)

add_executable(cppwiki_plugins_ui_tests
  plugins/plugin_ui_test.cc
)

target_include_directories(cppwiki_plugins_ui_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_plugins_ui_tests
  PRIVATE
    Qt6::Widgets
    cppwiki_plugins_ui
)

cppwiki_apply_common_options(cppwiki_plugins_ui_tests)

add_test(
  NAME cppwiki_plugins_ui_tests
  COMMAND cppwiki_plugins_ui_tests
)

# Issue #246: the document kind registry itself -- unchanged built-in keys, the once-per-key
# fallback for unknown keys, registration rules, and a kind that only the test registers.
add_executable(cppwiki_document_kind_registry_tests
  document/document_kind_registry_test.cc
)

target_link_libraries(cppwiki_document_kind_registry_tests
  PRIVATE
    cppwiki_document
    spdlog::spdlog
)

cppwiki_apply_common_options(cppwiki_document_kind_registry_tests)

add_test(
  NAME cppwiki_document_kind_registry_tests
  COMMAND cppwiki_document_kind_registry_tests
)

if (CPPWIKI_BUILD_ADMIN_CLI)
  add_executable(cppwiki_admin_cli_tests
    admin/admin_response_parsing_test.cc
    ${CMAKE_SOURCE_DIR}/src/admin/admin_response_parsing.cc
    ${CMAKE_SOURCE_DIR}/src/admin/admin_response_parsing.h
  )

  target_include_directories(cppwiki_admin_cli_tests
    PRIVATE
      ${CMAKE_SOURCE_DIR}/src
  )

  target_link_libraries(cppwiki_admin_cli_tests
    PRIVATE
      spdlog::spdlog
      reflectcpp::reflectcpp
  )

  cppwiki_apply_common_options(cppwiki_admin_cli_tests)

  add_test(
    NAME cppwiki_admin_cli_tests
    COMMAND cppwiki_admin_cli_tests
  )

  # Exercises AdminTokenStore's Load/Save/Clear logic against a fake
  # KeychainBackend — no real secret-service daemon needed, so this stays
  # runnable in CI. SystemKeychainBackend (the hrantzsch/keychain-backed
  # implementation) is intentionally not linked/exercised here.
  add_executable(cppwiki_admin_token_store_tests
    admin/admin_token_store_test.cc
    ${CMAKE_SOURCE_DIR}/src/admin/admin_token_store.cc
    ${CMAKE_SOURCE_DIR}/src/admin/admin_token_store.h
    ${CMAKE_SOURCE_DIR}/src/admin/system_keychain_backend.cc
    ${CMAKE_SOURCE_DIR}/src/admin/system_keychain_backend.h
  )

  target_include_directories(cppwiki_admin_token_store_tests
    PRIVATE
      ${CMAKE_SOURCE_DIR}/src
  )

  target_link_libraries(cppwiki_admin_token_store_tests
    PRIVATE
      spdlog::spdlog
      keychain
  )

  cppwiki_apply_common_options(cppwiki_admin_token_store_tests)

  add_test(
    NAME cppwiki_admin_token_store_tests
    COMMAND cppwiki_admin_token_store_tests
  )
endif ()

add_executable(cppwiki_program_settings_tests
  app/program_settings_test.cc
  ${CMAKE_SOURCE_DIR}/src/app/program_settings.cc
  ${CMAKE_SOURCE_DIR}/src/app/program_settings.h
  ${CMAKE_SOURCE_DIR}/src/core/constants.h
  ${CMAKE_SOURCE_DIR}/src/core/qt_string.h
)

target_include_directories(cppwiki_program_settings_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_compile_definitions(cppwiki_program_settings_tests
  PRIVATE
    CPPWIKI_EDITOR_DIST_DIR="${CMAKE_SOURCE_DIR}/frontend/editor/dist"
)

target_link_libraries(cppwiki_program_settings_tests
  PRIVATE
    Qt6::Core
    spdlog::spdlog
)

cppwiki_apply_common_options(cppwiki_program_settings_tests)

add_test(
  NAME cppwiki_program_settings_tests
  COMMAND cppwiki_program_settings_tests
)

add_executable(cppwiki_ai_endpoint_tests
  core/ai_endpoint_test.cc
)

target_include_directories(cppwiki_ai_endpoint_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_ai_endpoint_tests
  PRIVATE
    Qt6::Core
    spdlog::spdlog
)

cppwiki_apply_common_options(cppwiki_ai_endpoint_tests)

add_test(
  NAME cppwiki_ai_endpoint_tests
  COMMAND cppwiki_ai_endpoint_tests
)

add_executable(cppwiki_ai_request_tests
  core/ai_request_test.cc
)

target_include_directories(cppwiki_ai_request_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_ai_request_tests
  PRIVATE
    Qt6::Core
    spdlog::spdlog
)

cppwiki_apply_common_options(cppwiki_ai_request_tests)

add_test(
  NAME cppwiki_ai_request_tests
  COMMAND cppwiki_ai_request_tests
)

add_executable(cppwiki_local_document_repository_tests
  storage/local_document_repository_test.cc
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)

target_include_directories(cppwiki_local_document_repository_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_local_document_repository_tests
  PRIVATE
    cppwiki_document
    spdlog::spdlog
    reflectcpp::reflectcpp
)

cppwiki_apply_common_options(cppwiki_local_document_repository_tests)

add_test(
  NAME cppwiki_local_document_repository_tests
  COMMAND cppwiki_local_document_repository_tests
)

add_executable(cppwiki_knowledge_record_tests
  knowledge/knowledge_record_test.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
)

target_include_directories(cppwiki_knowledge_record_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

cppwiki_apply_common_options(cppwiki_knowledge_record_tests)

add_test(
  NAME cppwiki_knowledge_record_tests
  COMMAND cppwiki_knowledge_record_tests
)

add_executable(cppwiki_text_foundry_engine_smoke_tests
  knowledge/text_foundry_engine_smoke_test.cc
)

target_link_libraries(cppwiki_text_foundry_engine_smoke_tests
  PRIVATE
    textfoundry_core
)

cppwiki_apply_common_options(cppwiki_text_foundry_engine_smoke_tests)

add_test(
  NAME cppwiki_text_foundry_engine_smoke_tests
  COMMAND cppwiki_text_foundry_engine_smoke_tests
)

add_executable(cppwiki_context_pack_composer_tests
  knowledge/context_pack_composer_test.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/context_pack_composer.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/context_pack_composer.h
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
)

target_include_directories(cppwiki_context_pack_composer_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_context_pack_composer_tests
  PRIVATE
    cppwiki_document
    textfoundry_core
    reflectcpp::reflectcpp
)

cppwiki_apply_common_options(cppwiki_context_pack_composer_tests)

add_test(
  NAME cppwiki_context_pack_composer_tests
  COMMAND cppwiki_context_pack_composer_tests
)

add_executable(cppwiki_context_pack_resolver_tests
  knowledge/context_pack_resolver_test.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/context_pack_composer.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/context_pack_composer.h
  ${CMAKE_SOURCE_DIR}/src/knowledge/context_pack_resolver.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/context_pack_resolver.h
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.cc
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)

target_include_directories(cppwiki_context_pack_resolver_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_context_pack_resolver_tests
  PRIVATE
    cppwiki_document
    textfoundry_core
    spdlog::spdlog
    reflectcpp::reflectcpp
)

cppwiki_apply_common_options(cppwiki_context_pack_resolver_tests)

add_test(
  NAME cppwiki_context_pack_resolver_tests
  COMMAND cppwiki_context_pack_resolver_tests
)

add_executable(cppwiki_context_pack_render_tests
  knowledge/context_pack_render_test.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/context_pack_composer.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/context_pack_composer.h
  ${CMAKE_SOURCE_DIR}/src/knowledge/context_pack_render.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/context_pack_render.h
  ${CMAKE_SOURCE_DIR}/src/knowledge/context_pack_resolver.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/context_pack_resolver.h
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.cc
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)

target_include_directories(cppwiki_context_pack_render_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_context_pack_render_tests
  PRIVATE
    cppwiki_document
    textfoundry_core
    spdlog::spdlog
    reflectcpp::reflectcpp
)

cppwiki_apply_common_options(cppwiki_context_pack_render_tests)

add_test(
  NAME cppwiki_context_pack_render_tests
  COMMAND cppwiki_context_pack_render_tests
)

add_executable(cppwiki_attachment_tests
  storage/attachment_test.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
)

target_include_directories(cppwiki_attachment_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_attachment_tests
  PRIVATE
    spdlog::spdlog
)

cppwiki_apply_common_options(cppwiki_attachment_tests)

add_test(
  NAME cppwiki_attachment_tests
  COMMAND cppwiki_attachment_tests
)

add_executable(cppwiki_file_document_repository_tests
  storage/file_document_repository_test.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.cc
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)

target_include_directories(cppwiki_file_document_repository_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_file_document_repository_tests
  PRIVATE
    cppwiki_document
    spdlog::spdlog
    reflectcpp::reflectcpp
)

cppwiki_apply_common_options(cppwiki_file_document_repository_tests)

add_test(
  NAME cppwiki_file_document_repository_tests
  COMMAND cppwiki_file_document_repository_tests
)

add_executable(cppwiki_workspace_archive_tests
  storage/workspace_archive_test.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.cc
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.h
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
  ${CMAKE_SOURCE_DIR}/src/storage/workspace_archive.cc
  ${CMAKE_SOURCE_DIR}/src/storage/workspace_archive.h
)

target_include_directories(cppwiki_workspace_archive_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_workspace_archive_tests
  PRIVATE
    cppwiki_document
    spdlog::spdlog
    reflectcpp::reflectcpp
)

cppwiki_apply_common_options(cppwiki_workspace_archive_tests)

add_test(
  NAME cppwiki_workspace_archive_tests
  COMMAND cppwiki_workspace_archive_tests
)

add_executable(cppwiki_document_sync_service_tests
  sync/document_sync_service_test.cc
  ${CMAKE_SOURCE_DIR}/src/app/program_settings.cc
  ${CMAKE_SOURCE_DIR}/src/app/program_settings.h
  ${CMAKE_SOURCE_DIR}/src/core/constants.h
  ${CMAKE_SOURCE_DIR}/src/core/qt_string.h
  ${CMAKE_SOURCE_DIR}/src/sync/document_sync_service.cc
  ${CMAKE_SOURCE_DIR}/src/sync/document_sync_service.h
  ${CMAKE_SOURCE_DIR}/src/sync/sync_service.cc
  ${CMAKE_SOURCE_DIR}/src/sync/sync_bootstrap.cc
  ${CMAKE_SOURCE_DIR}/src/sync/sync_bootstrap.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)

target_include_directories(cppwiki_document_sync_service_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_compile_definitions(cppwiki_document_sync_service_tests
  PRIVATE
    CPPWIKI_EDITOR_DIST_DIR="${CMAKE_SOURCE_DIR}/frontend/editor/dist"
)

target_link_libraries(cppwiki_document_sync_service_tests
  PRIVATE
    cppwiki_document
    Qt6::Core
    spdlog::spdlog
)

if(CPPWIKI_ENABLE_CBLITE_STORAGE)
  target_compile_definitions(cppwiki_document_sync_service_tests
    PRIVATE
      CPPWIKI_ENABLE_CBLITE_STORAGE
  )

  target_sources(cppwiki_document_sync_service_tests
    PRIVATE
      ${CMAKE_SOURCE_DIR}/src/storage/cblite_document_repository.cc
      ${CMAKE_SOURCE_DIR}/src/storage/cblite_document_repository.h
      # The CBLite repository validates attachments through this translation unit.
      ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
      ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
      ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
      ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
      ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
      ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
  )

  target_link_libraries(cppwiki_document_sync_service_tests
    PRIVATE
      CBLite::cblite
      reflectcpp::reflectcpp
  )
endif()

cppwiki_apply_common_options(cppwiki_document_sync_service_tests)

add_test(
  NAME cppwiki_document_sync_service_tests
  COMMAND cppwiki_document_sync_service_tests
)

add_executable(cppwiki_conflict_merge_model_tests
  gui/conflict_merge_model_test.cc
  ${CMAKE_SOURCE_DIR}/src/core/uuid.cc
  ${CMAKE_SOURCE_DIR}/src/core/uuid.h
  ${CMAKE_SOURCE_DIR}/src/gui/merge/conflict_merge_model.cc
  ${CMAKE_SOURCE_DIR}/src/gui/merge/conflict_merge_model.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)

target_include_directories(cppwiki_conflict_merge_model_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_conflict_merge_model_tests
  PRIVATE
    cppwiki_document
    Qt6::Core
    spdlog::spdlog
    reflectcpp::reflectcpp
)

cppwiki_apply_common_options(cppwiki_conflict_merge_model_tests)

add_test(
  NAME cppwiki_conflict_merge_model_tests
  COMMAND cppwiki_conflict_merge_model_tests
)

add_executable(cppwiki_document_tree_model_tests
  gui/document_tree_model_test.cc
  ${CMAKE_SOURCE_DIR}/src/gui/document_tree_model.cc
  ${CMAKE_SOURCE_DIR}/src/gui/document_tree_model.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)

target_include_directories(cppwiki_document_tree_model_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_document_tree_model_tests
  PRIVATE
    cppwiki_document
    Qt6::Core
    Qt6::Gui
    reflectcpp::reflectcpp
)

cppwiki_apply_common_options(cppwiki_document_tree_model_tests)

add_test(
  NAME cppwiki_document_tree_model_tests
  COMMAND cppwiki_document_tree_model_tests
)

add_executable(cppwiki_document_context_menu_tests
  gui/document_context_menu_test.cc
  ${CMAKE_SOURCE_DIR}/src/gui/document_context_menu.cc
  ${CMAKE_SOURCE_DIR}/src/gui/document_context_menu.h
)

target_include_directories(cppwiki_document_context_menu_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_document_context_menu_tests
  PRIVATE
    cppwiki_document
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
)

cppwiki_apply_common_options(cppwiki_document_context_menu_tests)

add_test(
  NAME cppwiki_document_context_menu_tests
  COMMAND cppwiki_document_context_menu_tests
)

# Issue #246: the production code that dispatches on a document kind -- tree icons, the "New
# document" menu, file import/export and the editor host -- must work for a kind that is only
# registered, by this test, without any production code knowing it.
add_executable(cppwiki_document_kind_dispatch_tests
  gui/document_kind_dispatch_test.cc
  ${CMAKE_SOURCE_DIR}/src/gui/document_context_menu.cc
  ${CMAKE_SOURCE_DIR}/src/gui/document_context_menu.h
  ${CMAKE_SOURCE_DIR}/src/gui/document_editor_host.cc
  ${CMAKE_SOURCE_DIR}/src/gui/document_editor_host.h
  ${CMAKE_SOURCE_DIR}/src/gui/document_file_exchange.cc
  ${CMAKE_SOURCE_DIR}/src/gui/document_file_exchange.h
  ${CMAKE_SOURCE_DIR}/src/gui/document_tree_model.cc
  ${CMAKE_SOURCE_DIR}/src/gui/document_tree_model.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)

target_include_directories(cppwiki_document_kind_dispatch_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_document_kind_dispatch_tests
  PRIVATE
    cppwiki_document
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    spdlog::spdlog
)

cppwiki_apply_common_options(cppwiki_document_kind_dispatch_tests)

add_test(
  NAME cppwiki_document_kind_dispatch_tests
  COMMAND cppwiki_document_kind_dispatch_tests
)

add_executable(cppwiki_conflict_merge_resolution_tests
  gui/conflict_merge_resolution_test.cc
  ${CMAKE_SOURCE_DIR}/src/gui/merge/conflict_merge_resolution.cc
  ${CMAKE_SOURCE_DIR}/src/gui/merge/conflict_merge_resolution.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)

target_include_directories(cppwiki_conflict_merge_resolution_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_conflict_merge_resolution_tests
  PRIVATE
    cppwiki_document
    Qt6::Core
    spdlog::spdlog
    reflectcpp::reflectcpp
)

cppwiki_apply_common_options(cppwiki_conflict_merge_resolution_tests)

add_test(
  NAME cppwiki_conflict_merge_resolution_tests
  COMMAND cppwiki_conflict_merge_resolution_tests
)

# Agent engine (issue #29): the shared tool-use dispatch loop, tested against a fake
# AgentTransport and a real AgentToolRegistry configured with test handlers -- no real network
# calls, no Qt dependency (the engine core is plain C++; QtAgentTransport, its production
# transport, is build-verified only via the cppwiki_app target, per ADR-015).
add_executable(cppwiki_agent_session_tests
  agent/agent_session_test.cc
  ${CMAKE_SOURCE_DIR}/src/agent/agent_message.h
  ${CMAKE_SOURCE_DIR}/src/agent/agent_session.h
)

target_include_directories(cppwiki_agent_session_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

cppwiki_apply_common_options(cppwiki_agent_session_tests)

add_test(
  NAME cppwiki_agent_session_tests
  COMMAND cppwiki_agent_session_tests
)

add_executable(cppwiki_agent_tool_registry_tests
  agent/agent_tool_registry_test.cc
  ${CMAKE_SOURCE_DIR}/src/agent/agent_tool_registry.h
)

target_include_directories(cppwiki_agent_tool_registry_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

cppwiki_apply_common_options(cppwiki_agent_tool_registry_tests)

add_test(
  NAME cppwiki_agent_tool_registry_tests
  COMMAND cppwiki_agent_tool_registry_tests
)

add_executable(cppwiki_agent_engine_tests
  agent/agent_engine_test.cc
  agent/fake_agent_transport.h
  ${CMAKE_SOURCE_DIR}/src/agent/agent_engine.h
  ${CMAKE_SOURCE_DIR}/src/agent/agent_message.h
  ${CMAKE_SOURCE_DIR}/src/agent/agent_session.h
  ${CMAKE_SOURCE_DIR}/src/agent/agent_tool_registry.h
  ${CMAKE_SOURCE_DIR}/src/agent/agent_transport.h
)

target_include_directories(cppwiki_agent_engine_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/agent
)

cppwiki_apply_common_options(cppwiki_agent_engine_tests)

add_test(
  NAME cppwiki_agent_engine_tests
  COMMAND cppwiki_agent_engine_tests
)

# Project board Table view (issue #117, part of the #113 umbrella) — kept as its own block
# linking against the cppwiki_project_board_table library target (see
# ../src/gui/project_board/table/CMakeLists.txt) instead of relisting its sources here, so the
# parallel KDGantt/QML pieces of #113 can add their own equivalent test blocks without touching
# these lines.
if (CPPWIKI_BUILD_DESKTOP_APP)
  add_executable(cppwiki_project_board_table_tests
    gui/project_board_table_model_test.cc
  )

  target_link_libraries(cppwiki_project_board_table_tests
    PRIVATE
      cppwiki_project_board_table
  )

  cppwiki_apply_common_options(cppwiki_project_board_table_tests)

  add_test(
    NAME cppwiki_project_board_table_tests
    COMMAND cppwiki_project_board_table_tests
  )
endif ()

# Standalone Project board Gantt widget (issue #113/#119), not yet wired into cppwiki_app; see
# src/gui/project_board/gantt/CMakeLists.txt for the library target this links against.
add_executable(cppwiki_project_board_gantt_tests
  gui/project_board_gantt_test.cc
)

target_link_libraries(cppwiki_project_board_gantt_tests
  PRIVATE
    cppwiki_project_board_gantt
)

cppwiki_apply_common_options(cppwiki_project_board_gantt_tests)

add_test(
  NAME cppwiki_project_board_gantt_tests
  COMMAND cppwiki_project_board_gantt_tests
)

# Standalone Project board Kanban widget (issue #113/#114), not yet wired into cppwiki_app; see
# src/gui/project_board/kanban/CMakeLists.txt for the library target this links against.
add_executable(cppwiki_kanban_board_tests
  gui/kanban_board_model_test.cc
)

target_link_libraries(cppwiki_kanban_board_tests
  PRIVATE
    cppwiki_kanban_board
)

cppwiki_apply_common_options(cppwiki_kanban_board_tests)

add_test(
  NAME cppwiki_kanban_board_tests
  COMMAND cppwiki_kanban_board_tests
)

if(CPPWIKI_ENABLE_CBLITE_STORAGE)
  add_executable(cppwiki_cblite_repository_tests
    storage/cblite_repository_test.cc
    ${CMAKE_SOURCE_DIR}/src/core/constants.h
    ${CMAKE_SOURCE_DIR}/src/sync/sync_bootstrap.cc
    ${CMAKE_SOURCE_DIR}/src/sync/sync_bootstrap.h
    ${CMAKE_SOURCE_DIR}/src/storage/cblite_document_repository.cc
    ${CMAKE_SOURCE_DIR}/src/storage/cblite_document_repository.h
    ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
    ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
    ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
    ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
    ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
  )

  target_include_directories(cppwiki_cblite_repository_tests
    PRIVATE
      ${CMAKE_SOURCE_DIR}/src
  )

  target_link_libraries(cppwiki_cblite_repository_tests
    PRIVATE
      cppwiki_document
      cppwiki_meeting
      cppwiki_document_access
      cppwiki_plugin_search_fts
      cppwiki_plugins
      CBLite::cblite
      Qt6::Core
      spdlog::spdlog
      reflectcpp::reflectcpp
  )

  cppwiki_apply_common_options(cppwiki_cblite_repository_tests)

  add_test(
    NAME cppwiki_cblite_repository_tests
    COMMAND cppwiki_cblite_repository_tests
  )

  add_executable(cppwiki_cblite_cpp_smoke_tests
    storage/cblite_cpp_smoke_test.cc
  )

  target_link_libraries(cppwiki_cblite_cpp_smoke_tests
    PRIVATE
      CBLite::cblite
      spdlog::spdlog
  )

  cppwiki_apply_common_options(cppwiki_cblite_cpp_smoke_tests)

  add_test(
    NAME cppwiki_cblite_cpp_smoke_tests
    COMMAND cppwiki_cblite_cpp_smoke_tests
  )

  # This executable is intentionally not registered as a default CTest test: it requires a
  # real Couchbase Server + Sync Gateway fixture. Run it through
  # tests/e2e/run_attachment_sync_e2e.sh, which starts and removes that isolated fixture.
  add_executable(cppwiki_attachment_sync_e2e_tests
    storage/attachment_sync_e2e_test.cc
    ${CMAKE_SOURCE_DIR}/src/core/constants.h
    ${CMAKE_SOURCE_DIR}/src/sync/sync_bootstrap.cc
    ${CMAKE_SOURCE_DIR}/src/sync/sync_bootstrap.h
    ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
    ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
    ${CMAKE_SOURCE_DIR}/src/storage/cblite_document_repository.cc
    ${CMAKE_SOURCE_DIR}/src/storage/cblite_document_repository.h
    ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
    ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
    ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
  )

  target_include_directories(cppwiki_attachment_sync_e2e_tests
    PRIVATE
      ${CMAKE_SOURCE_DIR}/src
  )

  target_link_libraries(cppwiki_attachment_sync_e2e_tests
    PRIVATE
      cppwiki_document
      CBLite::cblite
      Qt6::Core
      spdlog::spdlog
      reflectcpp::reflectcpp
  )

  cppwiki_apply_common_options(cppwiki_attachment_sync_e2e_tests)
endif()

if(CPPWIKI_BUILD_SERVER)
  # Mirrors the equivalent computation in src/CMakeLists.txt: needed to link
  # cppwiki_server_ai_chat_service_tests, which (via ai_chat_service.cc)
  # pulls in userver's HTTP client and its re2/abseil dependencies. Variables
  # set in src/CMakeLists.txt's scope are not visible here since tests/ is a
  # sibling add_subdirectory(), not a child of src/.
  find_package(absl CONFIG REQUIRED)
  string(TOUPPER "${CMAKE_BUILD_TYPE}" CPPWIKI_BUILD_TYPE_UPPER)
  get_target_property(
      CPPWIKI_ABSL_RAW_HASH_SET_ARCHIVE
      absl::raw_hash_set
      "IMPORTED_LOCATION_${CPPWIKI_BUILD_TYPE_UPPER}"
  )
  if (NOT CPPWIKI_ABSL_RAW_HASH_SET_ARCHIVE)
    get_target_property(CPPWIKI_ABSL_RAW_HASH_SET_ARCHIVE absl::raw_hash_set IMPORTED_LOCATION)
  endif ()

  add_executable(cppwiki_server_config_tests
    server/config/server_config_test.cc
    ${CMAKE_SOURCE_DIR}/src/server/config/runtime_config.cc
    ${CMAKE_SOURCE_DIR}/src/server/config/runtime_config.h
    ${CMAKE_SOURCE_DIR}/src/server/config/static_config_factory.cc
    ${CMAKE_SOURCE_DIR}/src/server/config/static_config_factory.h
    ${CMAKE_SOURCE_DIR}/src/core/constants.h
    ${CMAKE_SOURCE_DIR}/src/core/logging.cc
    ${CMAKE_SOURCE_DIR}/src/core/logging.h
  )

  target_include_directories(cppwiki_server_config_tests
    PRIVATE
      ${CMAKE_SOURCE_DIR}/src
  )

  target_link_libraries(cppwiki_server_config_tests
    PRIVATE
      CLI11::CLI11
      spdlog::spdlog
      reflectcpp::reflectcpp
      yaml-cpp
  )

  cppwiki_apply_common_options(cppwiki_server_config_tests)

  add_test(
    NAME cppwiki_server_config_tests
    COMMAND cppwiki_server_config_tests
  )

  add_executable(cppwiki_server_health_handler_tests
    server/http/health_handler_test.cc
    ${CMAKE_SOURCE_DIR}/src/server/dto/health_response.cc
    ${CMAKE_SOURCE_DIR}/src/server/dto/health_response.h
    ${CMAKE_SOURCE_DIR}/src/server/dto/response_envelope.cc
    ${CMAKE_SOURCE_DIR}/src/server/dto/response_envelope.h
    ${CMAKE_SOURCE_DIR}/src/core/constants.h
    ${CMAKE_SOURCE_DIR}/src/core/logging.cc
    ${CMAKE_SOURCE_DIR}/src/core/logging.h
  )

  target_include_directories(cppwiki_server_health_handler_tests
    PRIVATE
      ${CMAKE_SOURCE_DIR}/src
  )

  target_link_libraries(cppwiki_server_health_handler_tests
    PRIVATE
      spdlog::spdlog
      reflectcpp::reflectcpp
      userver::core
  )

  cppwiki_apply_common_options(cppwiki_server_health_handler_tests)

  add_test(
    NAME cppwiki_server_health_handler_tests
    COMMAND cppwiki_server_health_handler_tests
  )

  add_executable(cppwiki_server_lock_stub_tests
    server/http/lock_stub_test.cc
    ${CMAKE_SOURCE_DIR}/src/server/service/lock_service.cc
    ${CMAKE_SOURCE_DIR}/src/server/service/lock_service.h
    ${CMAKE_SOURCE_DIR}/src/core/logging.cc
    ${CMAKE_SOURCE_DIR}/src/core/logging.h
  )

  target_include_directories(cppwiki_server_lock_stub_tests
    PRIVATE
      ${CMAKE_SOURCE_DIR}/src
  )

  target_link_libraries(cppwiki_server_lock_stub_tests
    PRIVATE
      spdlog::spdlog
  )

  cppwiki_apply_common_options(cppwiki_server_lock_stub_tests)

  add_test(
    NAME cppwiki_server_lock_stub_tests
    COMMAND cppwiki_server_lock_stub_tests
  )

  add_executable(cppwiki_server_ai_chat_service_tests
    server/service/ai_chat_service_test.cc
    ${CMAKE_SOURCE_DIR}/src/server/service/ai_chat_service.cc
    ${CMAKE_SOURCE_DIR}/src/server/service/ai_chat_service.h
    ${CMAKE_SOURCE_DIR}/src/server/dto/ai_response.h
  )

  target_include_directories(cppwiki_server_ai_chat_service_tests
    PRIVATE
      ${CMAKE_SOURCE_DIR}/src
  )

  target_link_libraries(cppwiki_server_ai_chat_service_tests
    PRIVATE
      spdlog::spdlog
      userver::core
      absl::any
      absl::base
      absl::bits
      -Wl,--whole-archive
      ${CPPWIKI_ABSL_RAW_HASH_SET_ARCHIVE}
      -Wl,--no-whole-archive
      re2::re2
      absl::check
      absl::log
      absl::log_initialize
      absl::raw_hash_set
  )

  cppwiki_apply_common_options(cppwiki_server_ai_chat_service_tests)

  add_test(
    NAME cppwiki_server_ai_chat_service_tests
    COMMAND cppwiki_server_ai_chat_service_tests
  )

  add_executable(cppwiki_server_auth_checker_tests
    server/middleware/auth_checker_test.cc
    ${CMAKE_SOURCE_DIR}/src/server/middleware/auth_checker_impl.h
  )

  target_include_directories(cppwiki_server_auth_checker_tests
    PRIVATE
      ${CMAKE_SOURCE_DIR}/src
  )

  target_link_libraries(cppwiki_server_auth_checker_tests
    PRIVATE
      spdlog::spdlog
      userver::core
  )

  cppwiki_apply_common_options(cppwiki_server_auth_checker_tests)

  add_test(
    NAME cppwiki_server_auth_checker_tests
    COMMAND cppwiki_server_auth_checker_tests
  )
endif()

# Local meeting-transcription engine core (issue #240, ported from Sessio). The plain suites
# run with a fake VAD and recognizer — no models, no sherpa-onnx; the model suite runs the
# real GigaAM + Silero VAD path against the bundled example WAV (skipped, not failed, when
# the model files are absent; ctest passes CPPWIKI_MODELS_DIR so a full build runs it).
if (CPPWIKI_ENABLE_TRANSCRIPTION)
    foreach (cppwiki_transcription_suite
            engine:transcription_engine_test
            segmenter:transcription_segmenter_test
            resampler:transcription_resampler_test
            locator:transcription_locator_test)
        string(REGEX REPLACE ":.*" "" cppwiki_suite_name "${cppwiki_transcription_suite}")
        string(REGEX REPLACE ".*:" "" cppwiki_suite_file "${cppwiki_transcription_suite}")
        add_executable(cppwiki_transcription_${cppwiki_suite_name}_tests
                transcription/${cppwiki_suite_file}.cc
                transcription/transcription_test_support.h
        )

        target_include_directories(cppwiki_transcription_${cppwiki_suite_name}_tests
                PRIVATE
                ${CMAKE_SOURCE_DIR}
                ${CMAKE_SOURCE_DIR}/src
        )

        target_link_libraries(cppwiki_transcription_${cppwiki_suite_name}_tests
                PRIVATE
                cppwiki_transcription
        )

        cppwiki_apply_common_options(cppwiki_transcription_${cppwiki_suite_name}_tests)

        add_test(
                NAME cppwiki_transcription_${cppwiki_suite_name}_tests
                COMMAND cppwiki_transcription_${cppwiki_suite_name}_tests
        )
    endforeach ()

    add_executable(cppwiki_transcription_model_tests
            transcription/transcription_model_test.cc
    )

    target_include_directories(cppwiki_transcription_model_tests
            PRIVATE
            ${CMAKE_SOURCE_DIR}
            ${CMAKE_SOURCE_DIR}/src
            ${CPPWIKI_SHERPA_SOURCE_DIR}
    )

    target_link_libraries(cppwiki_transcription_model_tests
            PRIVATE
            cppwiki_transcription
            cppwiki_transcription_sherpa
            sherpa-onnx-cxx-api
    )

    # sherpa-onnx and ONNX Runtime build as shared libraries under the build tree; without
    # these RPATH entries the test binary cannot find libsherpa-onnx-*.so/libonnxruntime.so.
    set_target_properties(cppwiki_transcription_model_tests PROPERTIES
            BUILD_RPATH "${CMAKE_BINARY_DIR}/lib;${CPPWIKI_ONNXRUNTIME_LIB_DIR}"
    )

    if (WIN32)
        # The exe needs the sherpa/ONNX Runtime DLLs beside it (no rpath on Windows).
        add_custom_command(TARGET cppwiki_transcription_model_tests POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:sherpa-onnx-c-api>
                $<TARGET_FILE:sherpa-onnx-cxx-api>
                ${CPPWIKI_ONNXRUNTIME_LIBS}
                $<TARGET_FILE_DIR:cppwiki_transcription_model_tests>
                VERBATIM)
    endif ()

    add_dependencies(cppwiki_transcription_model_tests cppwiki_transcription_models)

    add_test(
            NAME cppwiki_transcription_model_tests
            COMMAND cppwiki_transcription_model_tests
    )

    set_tests_properties(cppwiki_transcription_model_tests PROPERTIES
            ENVIRONMENT "CPPWIKI_MODELS_DIR=${CPPWIKI_MODELS_DIR}"
    )
endif ()

# Meeting call service (issue #248): the call/track/engine lifecycle against fake capture and
# transport backends, and the service plugin's manifest/event plumbing through the plugin host.
if (CPPWIKI_ENABLE_CALL_SERVICE AND CPPWIKI_ENABLE_TRANSCRIPTION)
    add_executable(cppwiki_call_service_tests
            call/call_service_test.cc
            call/fake_call_backends.h
    )

    target_include_directories(cppwiki_call_service_tests
            PRIVATE
            ${CMAKE_SOURCE_DIR}/src
            ${CMAKE_SOURCE_DIR}/tests
            ${CMAKE_SOURCE_DIR}/tests/transcription
    )

    target_link_libraries(cppwiki_call_service_tests
            PRIVATE
            cppwiki_call
            cppwiki_transcription
    )

    cppwiki_apply_common_options(cppwiki_call_service_tests)

    add_test(
            NAME cppwiki_call_service_tests
            COMMAND cppwiki_call_service_tests
    )

    add_executable(cppwiki_call_service_plugin_tests
            call/call_service_plugin_test.cc
            call/fake_call_backends.h
    )

    target_include_directories(cppwiki_call_service_plugin_tests
            PRIVATE
            ${CMAKE_SOURCE_DIR}/src
            ${CMAKE_SOURCE_DIR}/tests
            ${CMAKE_SOURCE_DIR}/tests/transcription
    )

    target_link_libraries(cppwiki_call_service_plugin_tests
            PRIVATE
            cppwiki_call_service_plugin
            cppwiki_call
            cppwiki_plugins
            cppwiki_transcription
            Qt6::Core
            spdlog::spdlog
    )

    cppwiki_apply_common_options(cppwiki_call_service_plugin_tests)

    add_test(
            NAME cppwiki_call_service_plugin_tests
            COMMAND cppwiki_call_service_plugin_tests
    )
endif ()

# Meeting document kind and transcript persistence (issue #249).
add_executable(cppwiki_meeting_document_tests
  meeting/meeting_document_test.cc
)

target_include_directories(cppwiki_meeting_document_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_meeting_document_tests
  PRIVATE
    cppwiki_document
    Qt6::Core
)

cppwiki_apply_common_options(cppwiki_meeting_document_tests)

add_test(
  NAME cppwiki_meeting_document_tests
  COMMAND cppwiki_meeting_document_tests
)

add_executable(cppwiki_meeting_recorder_tests
  meeting/meeting_recorder_test.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.cc
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)

target_include_directories(cppwiki_meeting_recorder_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_meeting_recorder_tests
  PRIVATE
    cppwiki_meeting
    cppwiki_document
    Qt6::Core
    spdlog::spdlog
    reflectcpp::reflectcpp
)

cppwiki_apply_common_options(cppwiki_meeting_recorder_tests)

add_test(
  NAME cppwiki_meeting_recorder_tests
  COMMAND cppwiki_meeting_recorder_tests
)

if (CPPWIKI_ENABLE_CALL_SERVICE AND CPPWIKI_ENABLE_TRANSCRIPTION)
    add_executable(cppwiki_meeting_call_integration_tests
      meeting/meeting_call_integration_test.cc
      call/fake_call_backends.h
      ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
      ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
      ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
      ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
      ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.cc
      ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.h
      ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
    )

    target_include_directories(cppwiki_meeting_call_integration_tests
      PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/tests
        ${CMAKE_SOURCE_DIR}/tests/call
        ${CMAKE_SOURCE_DIR}/tests/transcription
    )

    target_link_libraries(cppwiki_meeting_call_integration_tests
      PRIVATE
        cppwiki_call_service_plugin
        cppwiki_call
        cppwiki_meeting
        cppwiki_plugins
        cppwiki_transcription
        Qt6::Core
        spdlog::spdlog
        reflectcpp::reflectcpp
    )

    cppwiki_apply_common_options(cppwiki_meeting_call_integration_tests)

    add_test(
      NAME cppwiki_meeting_call_integration_tests
      COMMAND cppwiki_meeting_call_integration_tests
    )
endif ()

add_executable(cppwiki_meeting_record_editor_tests
  gui/meeting_record_editor_test.cc
  ${CMAKE_SOURCE_DIR}/src/gui/meeting/meeting_record_editor.cc
  ${CMAKE_SOURCE_DIR}/src/gui/meeting/meeting_record_editor.h
)

target_include_directories(cppwiki_meeting_record_editor_tests
  PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(cppwiki_meeting_record_editor_tests
  PRIVATE
    cppwiki_document
    Qt6::Core
    Qt6::Widgets
)

cppwiki_apply_common_options(cppwiki_meeting_record_editor_tests)

add_test(
  NAME cppwiki_meeting_record_editor_tests
  COMMAND cppwiki_meeting_record_editor_tests
)

add_executable(cppwiki_summary_pipeline_tests
  prompter/summary_pipeline_tests.cc
)
target_include_directories(cppwiki_summary_pipeline_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_summary_pipeline_tests PRIVATE cppwiki_prompter)
cppwiki_apply_common_options(cppwiki_summary_pipeline_tests)
add_test(NAME cppwiki_summary_pipeline_tests COMMAND cppwiki_summary_pipeline_tests)

add_executable(cppwiki_live_points_pipeline_tests
  prompter/live_points_pipeline_tests.cc
)
target_include_directories(cppwiki_live_points_pipeline_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_live_points_pipeline_tests PRIVATE cppwiki_prompter)
cppwiki_apply_common_options(cppwiki_live_points_pipeline_tests)
add_test(NAME cppwiki_live_points_pipeline_tests COMMAND cppwiki_live_points_pipeline_tests)

add_executable(cppwiki_meeting_summary_plugin_tests
  prompter/meeting_summary_plugin_test.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.cc
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)
target_include_directories(cppwiki_meeting_summary_plugin_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_meeting_summary_plugin_tests
  PRIVATE
    cppwiki_plugin_meeting_summary
    cppwiki_meeting
    cppwiki_document
    cppwiki_plugins
    cppwiki_prompter
    Qt6::Core
    spdlog::spdlog
    reflectcpp::reflectcpp
)
cppwiki_apply_common_options(cppwiki_meeting_summary_plugin_tests)
add_test(NAME cppwiki_meeting_summary_plugin_tests COMMAND cppwiki_meeting_summary_plugin_tests)

add_executable(cppwiki_live_prompter_plugin_tests
  prompter/live_prompter_plugin_test.cc
)
target_include_directories(cppwiki_live_prompter_plugin_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_live_prompter_plugin_tests
  PRIVATE
    cppwiki_plugin_live_prompter
    cppwiki_plugins
    cppwiki_prompter
    Qt6::Core
    Qt6::Widgets
)
cppwiki_apply_common_options(cppwiki_live_prompter_plugin_tests)
add_test(NAME cppwiki_live_prompter_plugin_tests COMMAND cppwiki_live_prompter_plugin_tests)

add_executable(cppwiki_prompter_evaluation_tests
  prompter/prompter_evaluation_test.cc
)
target_include_directories(cppwiki_prompter_evaluation_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(cppwiki_prompter_evaluation_tests
  PRIVATE
    CPPWIKI_PROMPTER_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/prompter/fixtures"
)
target_link_libraries(cppwiki_prompter_evaluation_tests PRIVATE cppwiki_prompter)
cppwiki_apply_common_options(cppwiki_prompter_evaluation_tests)
add_test(NAME cppwiki_prompter_evaluation_tests COMMAND cppwiki_prompter_evaluation_tests)

add_executable(cppwiki_prompter_generation_runner_tests
  prompter/generation_runner_test.cc
)
target_include_directories(cppwiki_prompter_generation_runner_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_prompter_generation_runner_tests PRIVATE cppwiki_prompter)
cppwiki_apply_common_options(cppwiki_prompter_generation_runner_tests)
add_test(NAME cppwiki_prompter_generation_runner_tests COMMAND cppwiki_prompter_generation_runner_tests)

# Matrix token wire contract (issue #282): the broker response must round-trip sessionId.
add_executable(cppwiki_backend_matrix_token_tests
  backend/matrix_token_result_test.cc
)
target_include_directories(cppwiki_backend_matrix_token_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_backend_matrix_token_tests
  PRIVATE
    Qt6::Core
)
cppwiki_apply_common_options(cppwiki_backend_matrix_token_tests)
add_test(NAME cppwiki_backend_matrix_token_tests COMMAND cppwiki_backend_matrix_token_tests)

# Huddle invitation wire contract: the desktop bridge must parse the server-issued link.
add_executable(cppwiki_backend_huddle_tests
  backend/huddle_result_test.cc
)
target_include_directories(cppwiki_backend_huddle_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_backend_huddle_tests
  PRIVATE
    Qt6::Core
)
cppwiki_apply_common_options(cppwiki_backend_huddle_tests)
add_test(NAME cppwiki_backend_huddle_tests COMMAND cppwiki_backend_huddle_tests)

add_executable(cppwiki_search_fts_plugin_tests
  plugins/search_fts_plugin_test.cc
  ${CMAKE_SOURCE_DIR}/src/gui/unified_search_dialog.cc
  ${CMAKE_SOURCE_DIR}/src/gui/unified_search_dialog.h
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.cc
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)
target_include_directories(cppwiki_search_fts_plugin_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_search_fts_plugin_tests
  PRIVATE
    cppwiki_plugin_search_fts
    cppwiki_document_access
    cppwiki_document
    cppwiki_plugins
    cppwiki_plugins_ui
    Qt6::Core
    Qt6::Widgets
    spdlog::spdlog
    reflectcpp::reflectcpp
)
cppwiki_apply_common_options(cppwiki_search_fts_plugin_tests)
add_test(NAME cppwiki_search_fts_plugin_tests COMMAND cppwiki_search_fts_plugin_tests)

add_executable(cppwiki_markdown_page_schema_tests
  document/markdown_page_schema_test.cc
)
target_include_directories(cppwiki_markdown_page_schema_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_markdown_page_schema_tests PRIVATE cppwiki_document)
cppwiki_apply_common_options(cppwiki_markdown_page_schema_tests)
add_test(NAME cppwiki_markdown_page_schema_tests COMMAND cppwiki_markdown_page_schema_tests)

add_executable(cppwiki_markdown_page_viewer_tests
  gui/markdown_page_viewer_test.cc
  ${CMAKE_SOURCE_DIR}/src/gui/markdown/markdown_page_viewer.cc
  ${CMAKE_SOURCE_DIR}/src/gui/markdown/markdown_page_viewer.h
)
target_include_directories(cppwiki_markdown_page_viewer_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_markdown_page_viewer_tests
  PRIVATE
    cppwiki_document
    Qt6::Core
    Qt6::Widgets
)
cppwiki_apply_common_options(cppwiki_markdown_page_viewer_tests)
add_test(NAME cppwiki_markdown_page_viewer_tests COMMAND cppwiki_markdown_page_viewer_tests)

add_executable(cppwiki_outline_connector_plugin_tests
  plugins/outline_connector_plugin_test.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.cc
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)
target_include_directories(cppwiki_outline_connector_plugin_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_outline_connector_plugin_tests
  PRIVATE
    cppwiki_plugin_outline_connector
    cppwiki_plugin_search_fts
    cppwiki_document_access
    cppwiki_document
    cppwiki_plugins
    Qt6::Core
    spdlog::spdlog
    reflectcpp::reflectcpp
)
cppwiki_apply_common_options(cppwiki_outline_connector_plugin_tests)
add_test(NAME cppwiki_outline_connector_plugin_tests COMMAND cppwiki_outline_connector_plugin_tests)

add_executable(cppwiki_calendar_entities_schema_tests
  document/calendar_entities_schema_test.cc
)
target_include_directories(cppwiki_calendar_entities_schema_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_calendar_entities_schema_tests PRIVATE cppwiki_document Qt6::Core)
cppwiki_apply_common_options(cppwiki_calendar_entities_schema_tests)
add_test(NAME cppwiki_calendar_entities_schema_tests COMMAND cppwiki_calendar_entities_schema_tests)

add_executable(cppwiki_calendar_recurrence_tests
  calendar/calendar_recurrence_test.cc
)
target_include_directories(cppwiki_calendar_recurrence_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_calendar_recurrence_tests PRIVATE cppwiki_calendar Qt6::Core)
cppwiki_apply_common_options(cppwiki_calendar_recurrence_tests)
add_test(NAME cppwiki_calendar_recurrence_tests COMMAND cppwiki_calendar_recurrence_tests)

add_executable(cppwiki_calendar_service_tests
  calendar/calendar_service_test.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.cc
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)
target_include_directories(cppwiki_calendar_service_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_calendar_service_tests
  PRIVATE
    cppwiki_calendar
    cppwiki_document_access
    cppwiki_document
    cppwiki_plugins
    Qt6::Core
    spdlog::spdlog
    reflectcpp::reflectcpp
)
cppwiki_apply_common_options(cppwiki_calendar_service_tests)
add_test(NAME cppwiki_calendar_service_tests COMMAND cppwiki_calendar_service_tests)

add_executable(cppwiki_calendar_plugin_tests
  calendar/calendar_plugin_test.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.cc
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)
target_include_directories(cppwiki_calendar_plugin_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_calendar_plugin_tests
  PRIVATE
    cppwiki_plugin_calendar
    cppwiki_calendar
    cppwiki_document_access
    cppwiki_document
    cppwiki_plugins
    Qt6::Widgets
    spdlog::spdlog
    reflectcpp::reflectcpp
)
cppwiki_apply_common_options(cppwiki_calendar_plugin_tests)
add_test(NAME cppwiki_calendar_plugin_tests COMMAND cppwiki_calendar_plugin_tests)

add_executable(cppwiki_mail_plugin_core_tests
  mail/mail_plugin_core_test.cc
)
target_include_directories(cppwiki_mail_plugin_core_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_mail_plugin_core_tests
  PRIVATE
    cppwiki_mail
    cppwiki_calendar
    cppwiki_document
    Qt6::Core
)
cppwiki_apply_common_options(cppwiki_mail_plugin_core_tests)
add_test(NAME cppwiki_mail_plugin_core_tests COMMAND cppwiki_mail_plugin_core_tests)

add_executable(cppwiki_mail_plugin_tests
  mail/mail_plugin_test.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.cc
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)
target_include_directories(cppwiki_mail_plugin_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_mail_plugin_tests
  PRIVATE
    cppwiki_plugin_mail
    cppwiki_mail
    cppwiki_calendar
    cppwiki_document_access
    cppwiki_document
    cppwiki_plugins
    Qt6::Widgets
    spdlog::spdlog
    reflectcpp::reflectcpp
)
cppwiki_apply_common_options(cppwiki_mail_plugin_tests)
add_test(NAME cppwiki_mail_plugin_tests COMMAND cppwiki_mail_plugin_tests)

add_executable(cppwiki_ews_transport_tests
  mail/ews_transport_test.cc
)
target_include_directories(cppwiki_ews_transport_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_ews_transport_tests
  PRIVATE
    cppwiki_mail
    cppwiki_calendar
    cppwiki_document
    Qt6::Core
    Qt6::Network
)
cppwiki_apply_common_options(cppwiki_ews_transport_tests)
add_test(NAME cppwiki_ews_transport_tests COMMAND cppwiki_ews_transport_tests)

add_executable(cppwiki_ews_calendar_sync_tests
  mail/ews_calendar_sync_test.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.cc
  ${CMAKE_SOURCE_DIR}/src/knowledge/knowledge_record.h
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.cc
  ${CMAKE_SOURCE_DIR}/src/storage/attachment.h
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.cc
  ${CMAKE_SOURCE_DIR}/src/storage/file_document_repository.h
  ${CMAKE_SOURCE_DIR}/src/storage/local_document_repository.h
)
target_include_directories(cppwiki_ews_calendar_sync_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(cppwiki_ews_calendar_sync_tests
  PRIVATE
    cppwiki_mail
    cppwiki_calendar
    cppwiki_document_access
    cppwiki_document
    cppwiki_plugins
    Qt6::Core
    Qt6::Network
    spdlog::spdlog
    reflectcpp::reflectcpp
)
cppwiki_apply_common_options(cppwiki_ews_calendar_sync_tests)
add_test(NAME cppwiki_ews_calendar_sync_tests COMMAND cppwiki_ews_calendar_sync_tests)
