#ifndef CPPWIKI_SRC_APP_PROGRAM_SETTINGS_H_
#define CPPWIKI_SRC_APP_PROGRAM_SETTINGS_H_

#include <QJsonObject>
#include <QString>

class QSettings;

namespace cppwiki {

class ProgramSettings final {
 public:
  ProgramSettings(QString application_name, QString application_version, QString organization_name,
                  QString app_data_directory, QString database_directory,
                  QString editor_dist_directory, QString backend_base_url, bool backend_enabled,
                  QString auth_authorization_url, QString auth_token_url, QString auth_client_id,
                  QString auth_redirect_uri, bool auth_enabled, bool demo_collaboration_enabled,
                  QString demo_collaboration_user_id, bool sync_enabled,
                  int application_font_point_size, bool ai_features_enabled,
                  bool ai_autocomplete_enabled, bool ai_inline_suggestions_enabled,
                  QString ai_base_url, QString ai_model, bool ai_disable_thinking,
                  QString accent_color_key, bool ai_use_backend = true);

  [[nodiscard]] static auto FromDefaults() -> ProgramSettings;
  [[nodiscard]] static auto FromSettings(const QSettings& settings) -> ProgramSettings;
  void SaveToSettings(QSettings& settings) const;

  // Settings export/import (issue #157). Covers every user-facing preference except
  // ApplicationName/Version/OrganizationName (build-time constants) and the three path fields
  // (AppDataDirectory/DatabaseDirectory/EditorDistDirectory), which are machine/install-specific
  // and would be actively harmful to carry into an import on a different machine. Never includes
  // the local AI provider API key -- that lives in the OS keychain (AiApiKeyStore), not
  // ProgramSettings, and stays there.
  [[nodiscard]] auto ToJson() const -> QJsonObject;
  // Returns a copy of `base` with every field ToJson() covers overridden by `json` (falling back
  // to `base`'s current value for any field missing or type-mismatched in `json`, so an older or
  // hand-edited export file degrades gracefully instead of resetting those fields to defaults).
  // AppName/Version/Org and the three path fields always come from `base`, never from `json`.
  [[nodiscard]] static auto FromJson(const QJsonObject& json, const ProgramSettings& base)
      -> ProgramSettings;

  [[nodiscard]] auto ApplicationName() const -> const QString&;
  [[nodiscard]] auto ApplicationVersion() const -> const QString&;
  [[nodiscard]] auto OrganizationName() const -> const QString&;
  [[nodiscard]] auto AppDataDirectory() const -> const QString&;
  [[nodiscard]] auto DatabaseDirectory() const -> const QString&;
  [[nodiscard]] auto EditorDistDirectory() const -> const QString&;
  [[nodiscard]] auto BackendBaseUrl() const -> const QString&;
  [[nodiscard]] auto BackendEnabled() const -> bool;
  [[nodiscard]] auto AuthAuthorizationUrl() const -> const QString&;
  [[nodiscard]] auto AuthTokenUrl() const -> const QString&;
  [[nodiscard]] auto AuthClientId() const -> const QString&;
  [[nodiscard]] auto AuthRedirectUri() const -> const QString&;
  [[nodiscard]] auto AuthEnabled() const -> bool;
  [[nodiscard]] auto DemoCollaborationEnabled() const -> bool;
  [[nodiscard]] auto DemoCollaborationUserId() const -> const QString&;
  [[nodiscard]] auto SyncEnabled() const -> bool;
  [[nodiscard]] auto ApplicationFontPointSize() const -> int;
  [[nodiscard]] auto AiFeaturesEnabled() const -> bool;
  [[nodiscard]] auto AiAutocompleteEnabled() const -> bool;
  // Separate opt-in for inline ghost-text suggestions (issue #59); independent
  // of AiFeaturesEnabled()/AiAutocompleteEnabled().
  [[nodiscard]] auto AiInlineSuggestionsEnabled() const -> bool;
  // Local-key AI provider (ADR-012 addendum): OpenAI-compatible base URL and model name used
  // when no backend is configured. Empty means "use the OpenAI defaults".
  [[nodiscard]] auto AiBaseUrl() const -> const QString&;
  [[nodiscard]] auto AiModel() const -> const QString&;
  // When true, local-key requests send {"thinking": {"type": "disabled"}} so
  // providers that enable thinking by default (DeepSeek) return fast,
  // non-thinking answers.
  [[nodiscard]] auto AiDisableThinking() const -> bool;
  // True when AI requests should go through cppwiki_server while a backend is enabled. False
  // keeps the local-key provider active even with a backend connected (useful when the server
  // AI backend is not configured). Meaningless while no backend is enabled.
  [[nodiscard]] auto AiUseBackend() const -> bool;
  // Persistence key for the ADR-016 accent-color preset ("blue"/"violet"/"orange"/"green"); use
  // AccentColorFromKey() (see app/accent_color.h) to resolve it to an AccentColor.
  [[nodiscard]] auto AccentColorKey() const -> const QString&;

 private:
  QString application_name_;
  QString application_version_;
  QString organization_name_;
  QString app_data_directory_;
  QString database_directory_;
  QString editor_dist_directory_;
  QString backend_base_url_;
  bool backend_enabled_;
  QString auth_authorization_url_;
  QString auth_token_url_;
  QString auth_client_id_;
  QString auth_redirect_uri_;
  bool auth_enabled_;
  bool demo_collaboration_enabled_;
  QString demo_collaboration_user_id_;
  bool sync_enabled_;
  int application_font_point_size_;
  bool ai_features_enabled_;
  bool ai_autocomplete_enabled_;
  bool ai_inline_suggestions_enabled_;
  QString ai_base_url_;
  QString ai_model_;
  bool ai_disable_thinking_;
  QString accent_color_key_;
  bool ai_use_backend_;
};

}  // namespace cppwiki

#endif  // CPPWIKI_SRC_APP_PROGRAM_SETTINGS_H_
