#include "gui/settings_dialog.h"

#include <QAction>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStringList>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>
#include <oclero/qlementine/style/QlementineStyle.hpp>
#include <oclero/qlementine/widgets/ActionButton.hpp>
#include <oclero/qlementine/widgets/Label.hpp>
#include <oclero/qlementine/widgets/LineEdit.hpp>
#include <oclero/qlementine/widgets/SegmentedControl.hpp>

#include "app/accent_color.h"
#include "app/application.h"
#include "auth/ai_api_key_store.h"
#include "auth/keychain_credentials.h"
#include "core/constants.h"
#include "core/qt_string.h"
#include "plugins/calendar/calendar_plugin.h"
#include "plugins/host.h"
#include "plugins/mail/mail_plugin.h"
#include "plugins/outline_connector/outline_connector_plugin.h"

namespace cppwiki::gui {

namespace {

auto MakeReadOnlyPathLineEdit(const QString& value, QWidget* parent)
    -> oclero::qlementine::LineEdit* {
  auto* edit = new oclero::qlementine::LineEdit(parent);
  edit->setText(value);
  edit->setReadOnly(true);
  edit->setClearButtonEnabled(false);
  return edit;
}

// A round, checkable swatch button for one ADR-016 accent-color preset. Deliberately a plain
// QToolButton with a hand-rolled stylesheet (not oclero::qlementine::ActionButton or a full
// QColorDialog) — see ADR-016's "row of custom round swatch widgets" decision.
auto MakeAccentSwatchButton(AccentColor accent_color, QWidget* parent) -> QToolButton* {
  auto* button = new QToolButton(parent);
  button->setCheckable(true);
  button->setFixedSize(28, 28);
  button->setCursor(Qt::PointingHandCursor);
  button->setToolTip(ToAccentColorKey(accent_color));
  button->setProperty("accentColorKey", ToAccentColorKey(accent_color));

  const auto base_color = AccentColorBaseColor(accent_color);
  button->setStyleSheet(QStringLiteral("QToolButton {"
                                       "  background-color: %1;"
                                       "  border: 2px solid transparent;"
                                       "  border-radius: 14px;"
                                       "}"
                                       "QToolButton:checked {"
                                       "  border: 2px solid palette(text);"
                                       "}")
                            .arg(base_color.name()));
  return button;
}

auto MakeSectionPage(QWidget* parent, QFormLayout** out_form_layout) -> QWidget* {
  auto* page = new QWidget(parent);
  auto* form_layout = new QFormLayout(page);
  form_layout->setLabelAlignment(Qt::AlignLeft);
  form_layout->setFormAlignment(Qt::AlignTop);
  form_layout->setHorizontalSpacing(12);
  form_layout->setVerticalSpacing(10);
  *out_form_layout = form_layout;
  return page;
}

}  // namespace

SettingsDialog::SettingsDialog(const ProgramSettings& settings, QWidget* parent,
                               plugins::PluginHost* plugin_host)
    : QDialog(parent), current_settings_(settings), plugin_host_(plugin_host) {
  // Callers should avoid passing a QWidget parent whose subtree has its own style sheet applied
  // directly (via setStyleSheet()): Qt cascades a style sheet down the QObject parent/child tree
  // to every descendant, including dialogs that only pop up as their own top-level window
  // because a parent was supplied for ownership/centering. That would wrap this dialog's (and
  // SegmentedControl's) QStyle in an internal QStyleSheetStyle proxy, which breaks
  // qobject_cast<QlementineStyle*>(style()) inside AbstractItemListWidget/SegmentedControl the
  // same way an app-wide qApp->setStyleSheet() would. MainWindow itself never gets
  // setStyleSheet() called on it (see MainWindow::ApplyStylesheetToSafeDescendants()'s comment),
  // so parenting this dialog to MainWindow (see ShowSettingsDialog()) is safe and gives window
  // managers the transient-for hint tiling WMs need to float it instead of tiling it in.
  setWindowTitle(QStringLiteral("Settings"));
  setModal(true);
  resize(680, 580);

  auto* root_layout = new QVBoxLayout(this);
  root_layout->setContentsMargins(16, 16, 16, 16);
  root_layout->setSpacing(14);

  auto* title = new oclero::qlementine::Label(QStringLiteral("Application settings"),
                                              oclero::qlementine::TextRole::H2, this);
  root_layout->addWidget(title);

  auto* hint = new oclero::qlementine::Label(
      QStringLiteral("Adjust desktop appearance, inspect local storage and prepare optional "
                     "backend and auth settings."),
      oclero::qlementine::TextRole::Caption, this);
  hint->setWordWrap(true);
  root_layout->addWidget(hint);

  section_control_ = new oclero::qlementine::SegmentedControl(this);
  // AbstractItemListWidget (SegmentedControl's base) paints itself entirely by hand and reads
  // theme colors/fonts via qobject_cast<QlementineStyle*>(style()). As long as this dialog isn't
  // parented into a style-sheet-wrapped subtree (see the constructor comment above), style()
  // already returns the real QlementineStyle here. This explicit setStyle() call is kept as
  // defense-in-depth in case that ever changes.
  if (auto* qlementine_style = cppwiki::GetQlementineStyle()) {
    section_control_->setStyle(qlementine_style);
  }
  section_control_->addItem(QStringLiteral("General"));
  section_control_->addItem(QStringLiteral("Backend & Sync"));
  section_control_->addItem(QStringLiteral("Auth"));
  section_control_->addItem(QStringLiteral("Collaboration (demo)"));
  section_control_->addItem(QStringLiteral("AI"));
  section_control_->addItem(QStringLiteral("Outline"));
  section_control_->addItem(QStringLiteral("Calendar"));
  section_control_->addItem(QStringLiteral("Mail"));
  root_layout->addWidget(section_control_);

  section_stack_ = new QStackedWidget(this);
  root_layout->addWidget(section_stack_, 1);

  connect(section_control_, &oclero::qlementine::SegmentedControl::currentIndexChanged, this,
          [this]() { section_stack_->setCurrentIndex(section_control_->currentIndex()); });

  // General.
  QFormLayout* general_form_layout = nullptr;
  auto* general_page = MakeSectionPage(section_stack_, &general_form_layout);
  section_stack_->addWidget(general_page);

  font_size_spinbox_ = new QSpinBox(general_page);
  font_size_spinbox_->setRange(8, 24);
  font_size_spinbox_->setSuffix(QStringLiteral(" pt"));
  font_size_spinbox_->setValue(current_settings_.ApplicationFontPointSize());
  general_form_layout->addRow(QStringLiteral("Font size"), font_size_spinbox_);

  selected_accent_color_key_ = current_settings_.AccentColorKey();
  auto* accent_color_row = new QWidget(general_page);
  auto* accent_color_layout = new QHBoxLayout(accent_color_row);
  accent_color_layout->setContentsMargins(0, 0, 0, 0);
  accent_color_layout->setSpacing(10);
  accent_color_group_ = new QButtonGroup(this);
  accent_color_group_->setExclusive(true);
  const auto current_accent = AccentColorFromKey(selected_accent_color_key_);
  for (const auto accent_color :
       {AccentColor::kBlue, AccentColor::kViolet, AccentColor::kOrange, AccentColor::kGreen}) {
    auto* swatch_button = MakeAccentSwatchButton(accent_color, accent_color_row);
    swatch_button->setChecked(accent_color == current_accent);
    accent_color_group_->addButton(swatch_button);
    accent_color_layout->addWidget(swatch_button, 0, Qt::AlignVCenter);
    connect(swatch_button, &QToolButton::toggled, this, [this, accent_color](bool checked) {
      if (checked) {
        selected_accent_color_key_ = ToAccentColorKey(accent_color);
      }
    });
  }
  accent_color_layout->addStretch(1);
  general_form_layout->addRow(QStringLiteral("Accent color"), accent_color_row);

  auto* app_data_directory_edit =
      MakeReadOnlyPathLineEdit(current_settings_.AppDataDirectory(), general_page);
  // Bundled icon, not QIcon::fromTheme() -- see gui/workspace_rail_widget.cc's comment and
  // issue #182 (freedesktop icon-theme lookups return blank icons on Windows and are
  // unreliable in a bare AppImage sandbox on Linux).
  auto* open_app_data_folder_action =
      new QAction(QIcon(QStringLiteral(":/cppwiki/icons/action-folder-open.svg")),
                  QStringLiteral("Open application data folder"), this);
  auto* open_app_data_folder_button = new oclero::qlementine::ActionButton(general_page);
  open_app_data_folder_button->setAction(open_app_data_folder_action);
  open_app_data_folder_button->setMinimumWidth(160);
  connect(open_app_data_folder_action, &QAction::triggered, this, [app_data_directory_edit]() {
    const auto path = app_data_directory_edit->text().trimmed();
    if (!path.isEmpty()) {
      QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }
  });
  auto* app_data_folder_row = new QWidget(general_page);
  auto* app_data_folder_layout = new QHBoxLayout(app_data_folder_row);
  app_data_folder_layout->setContentsMargins(0, 0, 0, 0);
  app_data_folder_layout->setSpacing(8);
  app_data_folder_layout->addWidget(app_data_directory_edit, 1);
  app_data_folder_layout->addWidget(open_app_data_folder_button, 0);
  general_form_layout->addRow(QStringLiteral("Application data folder"), app_data_folder_row);

  auto* general_page_hint = new QLabel(
      QStringLiteral("This is where CppWiki keeps its local configuration and cached editor "
                     "assets on this machine. Document storage location is configured "
                     "separately under Backend & Sync."),
      general_page);
  general_page_hint->setWordWrap(true);
  general_form_layout->addRow(QString{}, general_page_hint);

  // Backend & Sync.
  QFormLayout* backend_form_layout = nullptr;
  auto* backend_page = MakeSectionPage(section_stack_, &backend_form_layout);
  section_stack_->addWidget(backend_page);

  backend_enabled_checkbox_ =
      new QCheckBox(QStringLiteral("Use backend when available"), backend_page);
  backend_enabled_checkbox_->setChecked(current_settings_.BackendEnabled());
  backend_form_layout->addRow(QStringLiteral("Backend"), backend_enabled_checkbox_);

  backend_base_url_edit_ = new oclero::qlementine::LineEdit(backend_page);
  backend_base_url_edit_->setText(current_settings_.BackendBaseUrl());
  backend_base_url_edit_->setPlaceholderText(QStringLiteral("http://127.0.0.1:8080"));
  backend_base_url_edit_->setEnabled(current_settings_.BackendEnabled());
  connect(backend_enabled_checkbox_, &QCheckBox::toggled, backend_base_url_edit_,
          &QWidget::setEnabled);
  backend_form_layout->addRow(QStringLiteral("Backend URL"), backend_base_url_edit_);

  sync_enabled_checkbox_ =
      new QCheckBox(QStringLiteral("Prepare authenticated document sync"), backend_page);
  sync_enabled_checkbox_->setChecked(current_settings_.SyncEnabled());
  backend_form_layout->addRow(QStringLiteral("Sync"), sync_enabled_checkbox_);

  database_directory_edit_ =
      MakeReadOnlyPathLineEdit(current_settings_.DatabaseDirectory(), backend_page);
  auto* open_folder_action =
      new QAction(QIcon(QStringLiteral(":/cppwiki/icons/action-folder-open.svg")),
                  QStringLiteral("Open database folder"), this);
  auto* open_folder_button = new oclero::qlementine::ActionButton(backend_page);
  open_folder_button->setAction(open_folder_action);
  open_folder_button->setMinimumWidth(160);
  connect(open_folder_action, &QAction::triggered, this, [this]() {
    const auto path = database_directory_edit_->text().trimmed();
    if (!path.isEmpty()) {
      QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }
  });
  auto* folder_row = new QWidget(backend_page);
  auto* folder_layout = new QHBoxLayout(folder_row);
  folder_layout->setContentsMargins(0, 0, 0, 0);
  folder_layout->setSpacing(8);
  folder_layout->addWidget(database_directory_edit_, 1);
  folder_layout->addWidget(open_folder_button, 0);
  backend_form_layout->addRow(QStringLiteral("Database folder"), folder_row);

  // Auth.
  QFormLayout* auth_form_layout = nullptr;
  auto* auth_page = MakeSectionPage(section_stack_, &auth_form_layout);
  section_stack_->addWidget(auth_page);

  auth_enabled_checkbox_ = new QCheckBox(QStringLiteral("Use desktop auth spike"), auth_page);
  auth_enabled_checkbox_->setChecked(current_settings_.AuthEnabled());
  auth_form_layout->addRow(QStringLiteral("Auth"), auth_enabled_checkbox_);

  auth_authorization_url_edit_ = new oclero::qlementine::LineEdit(auth_page);
  auth_authorization_url_edit_->setText(current_settings_.AuthAuthorizationUrl());
  auth_authorization_url_edit_->setPlaceholderText(
      QStringLiteral("https://auth.example/application/o/authorize/"));
  auth_authorization_url_edit_->setEnabled(current_settings_.AuthEnabled());
  auth_form_layout->addRow(QStringLiteral("Auth URL"), auth_authorization_url_edit_);

  auth_token_url_edit_ = new oclero::qlementine::LineEdit(auth_page);
  auth_token_url_edit_->setText(current_settings_.AuthTokenUrl());
  auth_token_url_edit_->setPlaceholderText(
      QStringLiteral("https://auth.example/application/o/token/"));
  auth_token_url_edit_->setEnabled(current_settings_.AuthEnabled());
  auth_form_layout->addRow(QStringLiteral("Auth token URL"), auth_token_url_edit_);

  auth_client_id_edit_ = new oclero::qlementine::LineEdit(auth_page);
  auth_client_id_edit_->setText(current_settings_.AuthClientId());
  auth_client_id_edit_->setPlaceholderText(QStringLiteral("cppwiki-desktop"));
  auth_client_id_edit_->setEnabled(current_settings_.AuthEnabled());
  auth_form_layout->addRow(QStringLiteral("Auth client ID"), auth_client_id_edit_);

  auth_redirect_uri_edit_ = new oclero::qlementine::LineEdit(auth_page);
  auth_redirect_uri_edit_->setText(current_settings_.AuthRedirectUri());
  auth_redirect_uri_edit_->setPlaceholderText(
      QStringLiteral("http://127.0.0.1:38080/auth/callback"));
  auth_redirect_uri_edit_->setEnabled(current_settings_.AuthEnabled());
  auth_form_layout->addRow(QStringLiteral("Auth redirect URI"), auth_redirect_uri_edit_);

  connect(auth_enabled_checkbox_, &QCheckBox::toggled, auth_authorization_url_edit_,
          &QWidget::setEnabled);
  connect(auth_enabled_checkbox_, &QCheckBox::toggled, auth_token_url_edit_, &QWidget::setEnabled);
  connect(auth_enabled_checkbox_, &QCheckBox::toggled, auth_client_id_edit_, &QWidget::setEnabled);
  connect(auth_enabled_checkbox_, &QCheckBox::toggled, auth_redirect_uri_edit_,
          &QWidget::setEnabled);

  // Collaboration (demo).
  QFormLayout* demo_form_layout = nullptr;
  auto* demo_page = MakeSectionPage(section_stack_, &demo_form_layout);
  section_stack_->addWidget(demo_page);

  demo_collaboration_enabled_checkbox_ =
      new QCheckBox(QStringLiteral("Override collaboration identity for local testing"), demo_page);
  demo_collaboration_enabled_checkbox_->setChecked(current_settings_.DemoCollaborationEnabled());
  demo_form_layout->addRow(QStringLiteral("Demo mode"), demo_collaboration_enabled_checkbox_);

  demo_collaboration_user_id_edit_ = new oclero::qlementine::LineEdit(demo_page);
  demo_collaboration_user_id_edit_->setText(current_settings_.DemoCollaborationUserId());
  demo_collaboration_user_id_edit_->setPlaceholderText(QStringLiteral("demo-alice"));
  demo_collaboration_user_id_edit_->setEnabled(current_settings_.DemoCollaborationEnabled());
  connect(demo_collaboration_enabled_checkbox_, &QCheckBox::toggled,
          demo_collaboration_user_id_edit_, &QWidget::setEnabled);
  demo_form_layout->addRow(QStringLiteral("Demo profile"), demo_collaboration_user_id_edit_);

  // AI.
  QFormLayout* ai_form_layout = nullptr;
  auto* ai_page = MakeSectionPage(section_stack_, &ai_form_layout);
  section_stack_->addWidget(ai_page);

  ai_features_enabled_checkbox_ = new QCheckBox(QStringLiteral("Enable AI features"), ai_page);
  ai_features_enabled_checkbox_->setChecked(current_settings_.AiFeaturesEnabled());
  ai_form_layout->addRow(QStringLiteral("AI features"), ai_features_enabled_checkbox_);

  ai_autocomplete_enabled_checkbox_ = new QCheckBox(QStringLiteral("Enable autocomplete"), ai_page);
  ai_autocomplete_enabled_checkbox_->setChecked(current_settings_.AiAutocompleteEnabled());
  ai_form_layout->addRow(QStringLiteral("Autocomplete"), ai_autocomplete_enabled_checkbox_);

  // Separate opt-in (issue #59): distinct from ai_features_enabled_checkbox_
  // above so users who want the toolbar/slash-menu AI features but find
  // inline suggestions distracting can disable just this one.
  ai_inline_suggestions_enabled_checkbox_ =
      new QCheckBox(QStringLiteral("Enable inline text suggestions"), ai_page);
  ai_inline_suggestions_enabled_checkbox_->setChecked(
      current_settings_.AiInlineSuggestionsEnabled());
  ai_form_layout->addRow(QStringLiteral("Inline suggestions"),
                         ai_inline_suggestions_enabled_checkbox_);

  ai_use_backend_checkbox_ =
      new QCheckBox(QStringLiteral("Route AI requests through the backend"), ai_page);
  ai_use_backend_checkbox_->setChecked(current_settings_.AiUseBackend());
  ai_use_backend_checkbox_->setToolTip(QStringLiteral(
      "When a backend is enabled, send AI requests through cppwiki_server. Uncheck this to keep "
      "using the local OpenAI-compatible provider below even while the backend is connected."));
  ai_form_layout->addRow(QStringLiteral("AI transport"), ai_use_backend_checkbox_);

  // Local-key provider (ADR-012 addendum): used when no backend is configured or when backend
  // AI routing is unchecked. The provider endpoint/model live in ProgramSettings (QSettings);
  // the key itself is read from / written to the OS keychain, never QSettings.
  auto* ai_base_url_label = new QLabel(QStringLiteral("AI provider URL"), ai_page);
  ai_base_url_edit_ = new oclero::qlementine::LineEdit(ai_page);
  ai_base_url_edit_->setText(current_settings_.AiBaseUrl());
  ai_base_url_edit_->setPlaceholderText(QStringLiteral("https://api.openai.com/v1"));
  ai_form_layout->addRow(ai_base_url_label, ai_base_url_edit_);

  auto* ai_model_label = new QLabel(QStringLiteral("AI model"), ai_page);
  ai_model_edit_ = new oclero::qlementine::LineEdit(ai_page);
  ai_model_edit_->setText(current_settings_.AiModel());
  ai_model_edit_->setPlaceholderText(QStringLiteral("gpt-4o-mini"));
  ai_form_layout->addRow(ai_model_label, ai_model_edit_);

  auto* ai_thinking_label = new QLabel(QStringLiteral("Thinking"), ai_page);
  ai_disable_thinking_checkbox_ = new QCheckBox(QStringLiteral("Disable model thinking"), ai_page);
  ai_disable_thinking_checkbox_->setChecked(current_settings_.AiDisableThinking());
  ai_form_layout->addRow(ai_thinking_label, ai_disable_thinking_checkbox_);

  auto* ai_local_api_key_label = new QLabel(QStringLiteral("Local AI provider API key"), ai_page);
  ai_local_api_key_edit_ = new oclero::qlementine::LineEdit(ai_page);
  ai_local_api_key_edit_->setPlaceholderText(QStringLiteral("sk-..."));
  ai_local_api_key_edit_->setEchoMode(QLineEdit::Password);
  ai_form_layout->addRow(ai_local_api_key_label, ai_local_api_key_edit_);

  ai_local_api_key_hint_ = new QLabel(
      QStringLiteral("Used when no backend is configured or when backend AI routing is "
                     "unchecked above. In that mode, AI requests go directly from this machine "
                     "to the AI provider, not through cppwiki_server. The provider URL must be "
                     "OpenAI-compatible: a base URL such as https://api.openai.com/v1 or a full "
                     ".../chat/completions endpoint. Disabling thinking sends {\"thinking\": "
                     "{\"type\": \"disabled\"}}, which DeepSeek supports; leave it off for "
                     "providers that reject unknown request fields."),
      ai_page);
  ai_local_api_key_hint_->setWordWrap(true);
  ai_form_layout->addRow(QString{}, ai_local_api_key_hint_);

  const auto update_local_api_key_visibility = [this, ai_base_url_label, ai_model_label,
                                                ai_thinking_label, ai_local_api_key_label]() {
    const auto use_backend =
        backend_enabled_checkbox_->isChecked() && ai_use_backend_checkbox_->isChecked();
    const auto show_local_key = !use_backend;
    QWidget* local_widgets[] = {ai_base_url_label,
                                ai_model_label,
                                ai_thinking_label,
                                ai_local_api_key_label,
                                ai_base_url_edit_,
                                ai_model_edit_,
                                ai_disable_thinking_checkbox_,
                                ai_local_api_key_edit_,
                                ai_local_api_key_hint_};
    for (auto* widget : local_widgets) {
      widget->setVisible(show_local_key);
    }
  };
  update_local_api_key_visibility();
  connect(backend_enabled_checkbox_, &QCheckBox::toggled, this, update_local_api_key_visibility);
  connect(ai_use_backend_checkbox_, &QCheckBox::toggled, this, update_local_api_key_visibility);

  ai_api_key_store_ =
      std::make_unique<auth::AiApiKeyStore>(ToQString(constants::kApplicationName), this);
  connect(ai_api_key_store_.get(), &auth::AiApiKeyStore::apiKeyLoaded, this,
          [this](const QString& api_key) { ai_local_api_key_edit_->setText(api_key); });
  ai_api_key_store_->Load();

  // Outline connector. Its URL/target workspace/collection allowlist are plugin settings in
  // QSettings (read through the platform IPluginSettings facade); the service token is only
  // ever read from and written to the OS keychain via the plugin Credentials facade.
  QFormLayout* outline_form_layout = nullptr;
  auto* outline_page = MakeSectionPage(section_stack_, &outline_form_layout);
  section_stack_->addWidget(outline_page);
  QSettings outline_settings;
  outline_base_url_edit_ = new oclero::qlementine::LineEdit(outline_page);
  outline_base_url_edit_->setText(outline_settings
                                      .value(ToQString(plugins::kOutlineBaseUrlSettingsKey),
                                             ToQString(plugins::kOutlineBaseUrlDefault))
                                      .toString());
  outline_form_layout->addRow(QStringLiteral("Outline URL"), outline_base_url_edit_);
  outline_workspace_edit_ = new oclero::qlementine::LineEdit(outline_page);
  outline_workspace_edit_->setText(outline_settings
                                       .value(ToQString(plugins::kOutlineWorkspaceSettingsKey),
                                              ToQString(plugins::kOutlineWorkspaceDefault))
                                       .toString());
  outline_form_layout->addRow(QStringLiteral("Local workspace"), outline_workspace_edit_);
  outline_collections_edit_ = new oclero::qlementine::LineEdit(outline_page);
  outline_collections_edit_->setPlaceholderText(
      QStringLiteral("Comma-separated collection ids; leave empty for all collections"));
  outline_collections_edit_->setText(
      outline_settings.value(ToQString(plugins::kOutlineCollectionsSettingsKey)).toString());
  outline_form_layout->addRow(QStringLiteral("Collections"), outline_collections_edit_);
  outline_token_edit_ = new oclero::qlementine::LineEdit(outline_page);
  outline_token_edit_->setEchoMode(QLineEdit::Password);
  outline_token_edit_->setPlaceholderText(QStringLiteral("Outline API token"));
  outline_form_layout->addRow(QStringLiteral("API token"), outline_token_edit_);
  outline_status_label_ = new QLabel(outline_page);
  outline_status_label_->setObjectName(QStringLiteral("outlineConnectorStatus"));
  outline_status_label_->setWordWrap(true);
  QString status_text =
      QStringLiteral("Connector status is available once the application starts.");
  if (plugin_host_ != nullptr) {
    if (const auto* surface =
            plugin_host_->Ui().Surface(std::string(plugins::kOutlineConnectorPluginId), "status");
        surface != nullptr) {
      QStringList lines;
      for (const auto& child : surface->children) {
        if (!child.text.empty()) {
          lines << QString::fromStdString(child.text);
        }
        for (const auto& [key, value] : child.key_values) {
          lines << QStringLiteral("%1: %2").arg(QString::fromStdString(key),
                                                QString::fromStdString(value));
        }
      }
      if (!lines.isEmpty()) {
        status_text = lines.join(QStringLiteral("\n"));
      }
    }
  }
  outline_status_label_->setText(status_text);
  outline_form_layout->addRow(QStringLiteral("Status"), outline_status_label_);
  auto* outline_sync_button = new QPushButton(QStringLiteral("Sync now"), outline_page);
  outline_sync_button->setEnabled(plugin_host_ != nullptr);
  connect(outline_sync_button, &QPushButton::clicked, this, [this]() {
    if (plugin_host_ == nullptr) {
      return;
    }
    plugin_host_->Bus().Publish("connector.outline.command.v1", "{\"action\":\"sync\"}");
    outline_status_label_->setText(
        QStringLiteral("Sync requested; status updates on the next refresh."));
  });
  outline_form_layout->addRow(QString(), outline_sync_button);
  auto* outline_hint = new QLabel(
      QStringLiteral("The token is stored in the OS keychain and never written to settings files."),
      outline_page);
  outline_hint->setWordWrap(true);
  outline_form_layout->addRow(QString(), outline_hint);
  outline_credentials_ =
      std::make_unique<auth::KeychainCredentials>(ToQString(constants::kApplicationName));
  const auto existing_outline_token =
      outline_credentials_->Acquire(std::string(plugins::kOutlineCredentialId));
  if (existing_outline_token) {
    outline_token_edit_->setText(QString::fromStdString(*existing_outline_token));
  }

  // Calendar plugin workspace. The calendar view stores events/clients/colleagues/groups as
  // normal documents in this workspace.
  QFormLayout* calendar_form_layout = nullptr;
  auto* calendar_page = MakeSectionPage(section_stack_, &calendar_form_layout);
  section_stack_->addWidget(calendar_page);
  calendar_workspace_edit_ = new oclero::qlementine::LineEdit(calendar_page);
  calendar_workspace_edit_->setObjectName(QStringLiteral("calendarWorkspaceEdit"));
  calendar_workspace_edit_->setText(outline_settings
                                        .value(ToQString(plugins::kCalendarWorkspaceSettingsKey),
                                               ToQString(plugins::kCalendarWorkspaceDefault))
                                        .toString());
  calendar_form_layout->addRow(QStringLiteral("Local workspace"), calendar_workspace_edit_);
  auto* calendar_hint = new QLabel(
      QStringLiteral("Calendar events and clients are stored as documents in this workspace."),
      calendar_page);
  calendar_hint->setWordWrap(true);
  calendar_form_layout->addRow(QString(), calendar_hint);

  QFormLayout* mail_form_layout = nullptr;
  auto* mail_page = MakeSectionPage(section_stack_, &mail_form_layout);
  section_stack_->addWidget(mail_page);
  mail_organizer_name_edit_ = new oclero::qlementine::LineEdit(mail_page);
  mail_organizer_name_edit_->setText(
      outline_settings.value(ToQString(plugins::kMailOrganizerNameSettingsKey)).toString());
  mail_form_layout->addRow(QStringLiteral("Organizer name"), mail_organizer_name_edit_);
  mail_organizer_email_edit_ = new oclero::qlementine::LineEdit(mail_page);
  mail_organizer_email_edit_->setText(
      outline_settings.value(ToQString(plugins::kMailOrganizerEmailSettingsKey)).toString());
  mail_form_layout->addRow(QStringLiteral("Organizer email"), mail_organizer_email_edit_);

  mail_ews_url_edit_ = new oclero::qlementine::LineEdit(mail_page);
  mail_ews_url_edit_->setObjectName(QStringLiteral("mailEwsUrl"));
  mail_ews_url_edit_->setPlaceholderText(
      QStringLiteral("https://exchange.example.com/EWS/Exchange.asmx"));
  mail_ews_url_edit_->setText(
      outline_settings.value(ToQString(plugins::kMailEwsUrlSettingsKey)).toString());
  mail_form_layout->addRow(QStringLiteral("EWS URL"), mail_ews_url_edit_);
  mail_ews_domain_edit_ = new oclero::qlementine::LineEdit(mail_page);
  mail_ews_domain_edit_->setObjectName(QStringLiteral("mailEwsDomain"));
  mail_ews_domain_edit_->setText(
      outline_settings.value(ToQString(plugins::kMailEwsDomainSettingsKey)).toString());
  mail_form_layout->addRow(QStringLiteral("EWS domain"), mail_ews_domain_edit_);
  mail_ews_username_edit_ = new oclero::qlementine::LineEdit(mail_page);
  mail_ews_username_edit_->setObjectName(QStringLiteral("mailEwsUsername"));
  mail_ews_username_edit_->setText(
      outline_settings.value(ToQString(plugins::kMailEwsUsernameSettingsKey)).toString());
  mail_form_layout->addRow(QStringLiteral("EWS username"), mail_ews_username_edit_);
  mail_ews_auth_combo_ = new QComboBox(mail_page);
  mail_ews_auth_combo_->setObjectName(QStringLiteral("mailEwsAuth"));
  mail_ews_auth_combo_->addItem(QStringLiteral("NTLM"), QStringLiteral("ntlm"));
  mail_ews_auth_combo_->addItem(QStringLiteral("Basic"), QStringLiteral("basic"));
  const auto auth_mode =
      outline_settings.value(ToQString(plugins::kMailEwsAuthSettingsKey), QStringLiteral("ntlm"))
          .toString();
  mail_ews_auth_combo_->setCurrentIndex(auth_mode == QStringLiteral("basic") ? 1 : 0);
  mail_form_layout->addRow(QStringLiteral("EWS auth"), mail_ews_auth_combo_);
  mail_ews_password_edit_ = new oclero::qlementine::LineEdit(mail_page);
  mail_ews_password_edit_->setObjectName(QStringLiteral("mailEwsPassword"));
  mail_ews_password_edit_->setEchoMode(QLineEdit::Password);
  mail_ews_password_edit_->setPlaceholderText(QStringLiteral("EWS password"));
  mail_form_layout->addRow(QStringLiteral("EWS password"), mail_ews_password_edit_);
  mail_calendar_workspace_edit_ = new oclero::qlementine::LineEdit(mail_page);
  mail_calendar_workspace_edit_->setObjectName(QStringLiteral("mailCalendarWorkspace"));
  mail_calendar_workspace_edit_->setText(
      outline_settings
          .value(ToQString(plugins::kMailCalendarWorkspaceSettingsKey),
                 ToQString(plugins::kMailCalendarWorkspaceDefault))
          .toString());
  mail_form_layout->addRow(QStringLiteral("Calendar workspace"), mail_calendar_workspace_edit_);
  mail_credentials_ =
      std::make_unique<auth::KeychainCredentials>(ToQString(constants::kApplicationName));
  const auto existing_ews_password =
      mail_credentials_->Acquire(std::string(plugins::kMailEwsPasswordCredentialId));
  if (existing_ews_password) {
    mail_ews_password_edit_->setText(QString::fromStdString(*existing_ews_password));
  }

  auto* mail_hint = new QLabel(
      QStringLiteral("The EWS password is stored in the OS keychain. Changing the EWS URL host "
                     "requires an application restart so the plugin manifest can allow it. The "
                     "authenticated Exchange account is the sender of queued invitations. The "
                     "calendar workspace for imported events should match Settings -> Calendar."),
      mail_page);
  mail_hint->setWordWrap(true);
  mail_form_layout->addRow(QString(), mail_hint);

  section_control_->setCurrentIndex(0);
  section_stack_->setCurrentIndex(0);

  auto* buttons = new QDialogButtonBox(this);
  // Export/Import (issue #157): ActionRole, not Accept/Reject -- these read/write a settings
  // file on disk and don't by themselves decide whether the dialog closes. Export never touches
  // dialog/app state; a successful Import repopulates the widgets above and then goes through
  // AcceptAndSave() itself, same as clicking Save.
  auto* export_button =
      buttons->addButton(QStringLiteral("Export..."), QDialogButtonBox::ActionRole);
  auto* import_button =
      buttons->addButton(QStringLiteral("Import..."), QDialogButtonBox::ActionRole);
  auto* cancel_button = buttons->addButton(QDialogButtonBox::Cancel);
  auto* save_button = buttons->addButton(QDialogButtonBox::Save);
  save_button->setDefault(true);

  connect(cancel_button, &QPushButton::clicked, this, &QDialog::reject);
  connect(save_button, &QPushButton::clicked, this, &SettingsDialog::AcceptAndSave);

  connect(export_button, &QPushButton::clicked, this, [this]() {
    const auto file_path = QFileDialog::getSaveFileName(this, QStringLiteral("Export Settings"),
                                                        QStringLiteral("cppwiki-settings.json"),
                                                        QStringLiteral("JSON files (*.json)"));
    if (file_path.isEmpty()) {
      return;
    }
    QFile file(file_path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      QMessageBox::warning(this, QStringLiteral("Export Settings"),
                           QStringLiteral("Could not write to %1.").arg(file_path));
      return;
    }
    file.write(QJsonDocument(BuildProgramSettings().ToJson()).toJson(QJsonDocument::Indented));
  });

  connect(import_button, &QPushButton::clicked, this, [this]() {
    const auto file_path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Import Settings"), QString{}, QStringLiteral("JSON files (*.json)"));
    if (file_path.isEmpty()) {
      return;
    }
    QFile file(file_path);
    if (!file.open(QIODevice::ReadOnly)) {
      QMessageBox::warning(this, QStringLiteral("Import Settings"),
                           QStringLiteral("Could not read %1.").arg(file_path));
      return;
    }
    QJsonParseError parse_error;
    const auto doc = QJsonDocument::fromJson(file.readAll(), &parse_error);
    if (parse_error.error != QJsonParseError::NoError || !doc.isObject()) {
      QMessageBox::warning(this, QStringLiteral("Import Settings"),
                           QStringLiteral("%1 is not a valid settings file.").arg(file_path));
      return;
    }
    // BuildProgramSettings() (not current_settings_) is the merge base, so path fields reflect
    // this dialog's own current state (unaffected by import either way) rather than reverting any
    // in-progress edit to them.
    ApplySettingsToWidgets(ProgramSettings::FromJson(doc.object(), BuildProgramSettings()));
    AcceptAndSave();
  });

  root_layout->addWidget(buttons);
}

SettingsDialog::~SettingsDialog() = default;

void SettingsDialog::AcceptAndSave() {
  // Persist the Outline connector settings before accepting. MainWindow saves ProgramSettings
  // after exec(); these keys are intentionally plugin settings (not part of ProgramSettings) so
  // other connectors can use the same facade later.
  {
    QSettings outline_settings;
    auto base_url = outline_base_url_edit_->text().trimmed();
    if (base_url.isEmpty()) {
      base_url = ToQString(plugins::kOutlineBaseUrlDefault);
    }
    auto workspace = outline_workspace_edit_->text().trimmed();
    if (workspace.isEmpty()) {
      workspace = ToQString(plugins::kOutlineWorkspaceDefault);
    }
    outline_settings.setValue(ToQString(plugins::kOutlineBaseUrlSettingsKey), base_url);
    outline_settings.setValue(ToQString(plugins::kOutlineWorkspaceSettingsKey), workspace);
    outline_settings.setValue(ToQString(plugins::kOutlineCollectionsSettingsKey),
                              outline_collections_edit_->text().trimmed());
    auto calendar_workspace = calendar_workspace_edit_->text().trimmed();
    if (calendar_workspace.isEmpty()) {
      calendar_workspace = ToQString(plugins::kCalendarWorkspaceDefault);
    }
    outline_settings.setValue(ToQString(plugins::kCalendarWorkspaceSettingsKey),
                              calendar_workspace);
    outline_settings.setValue(ToQString(plugins::kMailOrganizerNameSettingsKey),
                              mail_organizer_name_edit_->text().trimmed());
    outline_settings.setValue(ToQString(plugins::kMailOrganizerEmailSettingsKey),
                              mail_organizer_email_edit_->text().trimmed());
    outline_settings.setValue(ToQString(plugins::kMailEwsUrlSettingsKey),
                              mail_ews_url_edit_->text().trimmed());
    outline_settings.setValue(ToQString(plugins::kMailEwsDomainSettingsKey),
                              mail_ews_domain_edit_->text().trimmed());
    outline_settings.setValue(ToQString(plugins::kMailEwsUsernameSettingsKey),
                              mail_ews_username_edit_->text().trimmed());
    outline_settings.setValue(ToQString(plugins::kMailEwsAuthSettingsKey),
                              mail_ews_auth_combo_->currentData().toString());
    auto mail_calendar_workspace = mail_calendar_workspace_edit_->text().trimmed();
    if (mail_calendar_workspace.isEmpty()) {
      mail_calendar_workspace = ToQString(plugins::kMailCalendarWorkspaceDefault);
    }
    outline_settings.setValue(ToQString(plugins::kMailCalendarWorkspaceSettingsKey),
                              mail_calendar_workspace);
    outline_settings.sync();
  }
  if (outline_credentials_) {
    const auto token = outline_token_edit_->text().trimmed().toStdString();
    const bool token_saved =
        token.empty()
            ? outline_credentials_->Clear(std::string(plugins::kOutlineCredentialId))
            : outline_credentials_->Save(std::string(plugins::kOutlineCredentialId), token);
    if (!token_saved) {
      QMessageBox::warning(
          this, QStringLiteral("Outline token"),
          QStringLiteral("Could not update the Outline token in the OS keychain."));
    }
  }
  if (mail_credentials_) {
    const auto password = mail_ews_password_edit_->text().trimmed().toStdString();
    const bool password_saved =
        password.empty()
            ? mail_credentials_->Clear(std::string(plugins::kMailEwsPasswordCredentialId))
            : mail_credentials_->Save(std::string(plugins::kMailEwsPasswordCredentialId), password);
    if (!password_saved) {
      QMessageBox::warning(this, QStringLiteral("EWS password"),
                           QStringLiteral("Could not update the EWS password in the OS keychain."));
    }
  }
  const auto api_key = ai_local_api_key_edit_->text().trimmed();
  if (api_key.isEmpty()) {
    ai_api_key_store_->Clear();
  } else {
    ai_api_key_store_->Save(api_key);
  }
  // QKeychain jobs are asynchronous and parented to the store. The dialog is destroyed as
  // soon as it is accepted, taking a dialog-owned store (and its in-flight write job) with
  // it, so the key used to be silently lost. Hand the store to the dialog's parent (the main
  // window, or the application) so the write/delete completes.
  auto* store = ai_api_key_store_.release();
  store->setParent(parentWidget() != nullptr ? static_cast<QObject*>(parentWidget())
                                             : QCoreApplication::instance());
  accept();
}

void SettingsDialog::ApplySettingsToWidgets(const ProgramSettings& settings) {
  font_size_spinbox_->setValue(settings.ApplicationFontPointSize());

  const auto accent_color = AccentColorFromKey(settings.AccentColorKey());
  for (auto* button : accent_color_group_->buttons()) {
    if (button->property("accentColorKey").toString() == ToAccentColorKey(accent_color)) {
      button->setChecked(true);
      break;
    }
  }

  backend_enabled_checkbox_->setChecked(settings.BackendEnabled());
  backend_base_url_edit_->setText(settings.BackendBaseUrl());
  auth_enabled_checkbox_->setChecked(settings.AuthEnabled());
  auth_authorization_url_edit_->setText(settings.AuthAuthorizationUrl());
  auth_token_url_edit_->setText(settings.AuthTokenUrl());
  auth_client_id_edit_->setText(settings.AuthClientId());
  auth_redirect_uri_edit_->setText(settings.AuthRedirectUri());
  demo_collaboration_enabled_checkbox_->setChecked(settings.DemoCollaborationEnabled());
  demo_collaboration_user_id_edit_->setText(settings.DemoCollaborationUserId());
  sync_enabled_checkbox_->setChecked(settings.SyncEnabled());
  ai_features_enabled_checkbox_->setChecked(settings.AiFeaturesEnabled());
  ai_use_backend_checkbox_->setChecked(settings.AiUseBackend());
  ai_autocomplete_enabled_checkbox_->setChecked(settings.AiAutocompleteEnabled());
  ai_inline_suggestions_enabled_checkbox_->setChecked(settings.AiInlineSuggestionsEnabled());
  ai_base_url_edit_->setText(settings.AiBaseUrl());
  ai_model_edit_->setText(settings.AiModel());
  ai_disable_thinking_checkbox_->setChecked(settings.AiDisableThinking());
}

auto SettingsDialog::BuildProgramSettings() const -> ProgramSettings {
  const auto backend_base_url = backend_base_url_edit_->text().trimmed().isEmpty()
                                    ? current_settings_.BackendBaseUrl()
                                    : backend_base_url_edit_->text().trimmed();
  const auto auth_authorization_url = auth_authorization_url_edit_->text().trimmed();
  const auto auth_token_url = auth_token_url_edit_->text().trimmed();
  const auto auth_client_id = auth_client_id_edit_->text().trimmed();
  const auto auth_redirect_uri = auth_redirect_uri_edit_->text().trimmed().isEmpty()
                                     ? current_settings_.AuthRedirectUri()
                                     : auth_redirect_uri_edit_->text().trimmed();
  const auto demo_collaboration_user_id = demo_collaboration_user_id_edit_->text().trimmed();

  return ProgramSettings(
      current_settings_.ApplicationName(), current_settings_.ApplicationVersion(),
      current_settings_.OrganizationName(), current_settings_.AppDataDirectory(),
      current_settings_.DatabaseDirectory(), current_settings_.EditorDistDirectory(),
      backend_base_url, backend_enabled_checkbox_->isChecked(), auth_authorization_url,
      auth_token_url, auth_client_id, auth_redirect_uri, auth_enabled_checkbox_->isChecked(),
      demo_collaboration_enabled_checkbox_->isChecked(), demo_collaboration_user_id,
      sync_enabled_checkbox_->isChecked(), font_size_spinbox_->value(),
      ai_features_enabled_checkbox_->isChecked(), ai_autocomplete_enabled_checkbox_->isChecked(),
      ai_inline_suggestions_enabled_checkbox_->isChecked(), ai_base_url_edit_->text().trimmed(),
      ai_model_edit_->text().trimmed(), ai_disable_thinking_checkbox_->isChecked(),
      selected_accent_color_key_, ai_use_backend_checkbox_->isChecked());
}

}  // namespace cppwiki::gui
