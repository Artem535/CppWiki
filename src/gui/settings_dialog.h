#ifndef CPPWIKI_SRC_GUI_SETTINGS_DIALOG_H_
#define CPPWIKI_SRC_GUI_SETTINGS_DIALOG_H_

#include <QDialog>
#include <memory>

#include "app/accent_color.h"
#include "app/program_settings.h"

class QFormLayout;
class QCheckBox;
class QComboBox;
class QLabel;
class QSpinBox;
class QStackedWidget;
class QButtonGroup;

namespace oclero::qlementine {
class LineEdit;
class SegmentedControl;
}  // namespace oclero::qlementine

namespace cppwiki::auth {
class AiApiKeyStore;
class KeychainCredentials;
}  // namespace cppwiki::auth

namespace cppwiki::plugins {
class PluginHost;
}  // namespace cppwiki::plugins

namespace cppwiki::gui {

class SettingsDialog final : public QDialog {
  Q_OBJECT

 public:
  explicit SettingsDialog(const ProgramSettings& settings, QWidget* parent = nullptr,
                          plugins::PluginHost* plugin_host = nullptr);
  ~SettingsDialog() override;

  [[nodiscard]] auto BuildProgramSettings() const -> ProgramSettings;

 private:
  // Shared by the Save button and by a successful Import: writes the local AI key (or clears it)
  // and accepts the dialog, so MainWindow::ShowSettingsDialog() persists/applies the result the
  // same way regardless of which path produced it.
  void AcceptAndSave();
  // Repopulates every settings widget from `settings` (used after a successful settings import,
  // see AcceptAndSave()) -- the inverse of BuildProgramSettings().
  void ApplySettingsToWidgets(const ProgramSettings& settings);

  ProgramSettings current_settings_;
  oclero::qlementine::SegmentedControl* section_control_ = nullptr;
  QStackedWidget* section_stack_ = nullptr;
  QSpinBox* font_size_spinbox_ = nullptr;
  // ADR-016 accent-color swatch row (General page): one exclusively-checkable round swatch
  // button per AccentColor preset, keyed by ToAccentColorKey() in the button group's ID.
  QButtonGroup* accent_color_group_ = nullptr;
  QString selected_accent_color_key_;
  QCheckBox* backend_enabled_checkbox_ = nullptr;
  oclero::qlementine::LineEdit* backend_base_url_edit_ = nullptr;
  QCheckBox* auth_enabled_checkbox_ = nullptr;
  oclero::qlementine::LineEdit* auth_authorization_url_edit_ = nullptr;
  oclero::qlementine::LineEdit* auth_token_url_edit_ = nullptr;
  oclero::qlementine::LineEdit* auth_client_id_edit_ = nullptr;
  oclero::qlementine::LineEdit* auth_redirect_uri_edit_ = nullptr;
  QCheckBox* demo_collaboration_enabled_checkbox_ = nullptr;
  oclero::qlementine::LineEdit* demo_collaboration_user_id_edit_ = nullptr;
  QCheckBox* sync_enabled_checkbox_ = nullptr;
  oclero::qlementine::LineEdit* database_directory_edit_ = nullptr;
  QCheckBox* ai_features_enabled_checkbox_ = nullptr;
  QCheckBox* ai_autocomplete_enabled_checkbox_ = nullptr;
  // When the backend is enabled, routes AI requests through cppwiki_server. Unchecking it keeps
  // the local-key provider active on a backend-connected desktop (for example when the server
  // AI backend is not configured).
  QCheckBox* ai_use_backend_checkbox_ = nullptr;
  // Separate opt-in for inline ghost-text suggestions (issue #59); can be on
  // independent of ai_features_enabled_checkbox_.
  QCheckBox* ai_inline_suggestions_enabled_checkbox_ = nullptr;
  // Local-key AI provider endpoint and model (ADR-012 addendum), OpenAI-compatible. Shown
  // together with the local API key when no backend is configured.
  oclero::qlementine::LineEdit* ai_base_url_edit_ = nullptr;
  oclero::qlementine::LineEdit* ai_model_edit_ = nullptr;
  // Local-key request option: send {"thinking": {"type": "disabled"}} (DeepSeek
  // enables thinking by default; see ADR-012).
  QCheckBox* ai_disable_thinking_checkbox_ = nullptr;
  // Local-key fallback (ADR-012 addendum): only used/shown when no backend
  // is configured. The key itself is never held in ProgramSettings/QSettings
  // — it's read from and written to the OS keychain via ai_api_key_store_.
  oclero::qlementine::LineEdit* ai_local_api_key_edit_ = nullptr;
  QLabel* ai_local_api_key_hint_ = nullptr;
  std::unique_ptr<auth::AiApiKeyStore> ai_api_key_store_;
  oclero::qlementine::LineEdit* outline_base_url_edit_ = nullptr;
  oclero::qlementine::LineEdit* outline_workspace_edit_ = nullptr;
  oclero::qlementine::LineEdit* outline_collections_edit_ = nullptr;
  oclero::qlementine::LineEdit* outline_token_edit_ = nullptr;
  QLabel* outline_status_label_ = nullptr;
  oclero::qlementine::LineEdit* calendar_workspace_edit_ = nullptr;
  oclero::qlementine::LineEdit* mail_organizer_name_edit_ = nullptr;
  oclero::qlementine::LineEdit* mail_organizer_email_edit_ = nullptr;
  oclero::qlementine::LineEdit* mail_ews_url_edit_ = nullptr;
  oclero::qlementine::LineEdit* mail_ews_domain_edit_ = nullptr;
  oclero::qlementine::LineEdit* mail_ews_username_edit_ = nullptr;
  QComboBox* mail_ews_auth_combo_ = nullptr;
  oclero::qlementine::LineEdit* mail_ews_password_edit_ = nullptr;
  oclero::qlementine::LineEdit* mail_calendar_workspace_edit_ = nullptr;
  plugins::PluginHost* plugin_host_ = nullptr;
  std::unique_ptr<auth::KeychainCredentials> outline_credentials_;
  std::unique_ptr<auth::KeychainCredentials> mail_credentials_;
};

}  // namespace cppwiki::gui

#endif  // CPPWIKI_SRC_GUI_SETTINGS_DIALOG_H_
