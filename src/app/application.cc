#include "app/application.h"

#include <spdlog/spdlog.h>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QSettings>
#include <QStandardPaths>
#include <QStringList>
#include <QUrl>
#include <cstddef>
#include <filesystem>
#include <mutex>
#include <oclero/qlementine.hpp>
#include <optional>
#include <string>

#include "app/accent_color.h"
#include "app/application_stylesheet.h"
#include "auth/ai_api_key_store.h"
#include "auth/auth_session_manager.h"
#include "auth/keychain_credentials.h"
#include "backend/backend_client.h"
#include "core/ai_endpoint.h"
#include "core/constants.h"
#include "core/qt_string.h"
#include "gui/document_kind_editors.h"
#include "gui/page.h"
#include "meeting/meeting_recorder.h"
#include "plugins/calendar/calendar_document_viewer.h"
#include "plugins/calendar/calendar_plugin.h"
#include "plugins/executor.h"
#include "plugins/host.h"
#include "plugins/live_prompter/live_prompter_plugin.h"
#include "plugins/mail/mail_plugin.h"
#include "plugins/meeting_summary/meeting_summary_plugin.h"
#include "plugins/outline_connector/outline_connector_plugin.h"
#include "plugins/platform_services.h"
#include "plugins/search_fts/wiki_fts_plugin.h"
#include "prompter/cloud_engine.h"
#include "prompter/generation_runner.h"
#include "storage/document_access.h"
#include "storage/repository_factory.h"
#if defined(CPPWIKI_ENABLE_CALL_SERVICE)
#include "call/call_service_runtime.h"
#include "plugins/call_service/call_service_plugin.h"
#endif

namespace cppwiki {

namespace {

// Non-owning; owned by QApplication (parented to it). Kept outside the class as a stable
// accessor for code that needs the real QlementineStyle instance (e.g. sizing hints computed
// before a widget is fully parented). See MainWindow::ApplyStylesheetToSafeDescendants()'s
// comment for why main_window_ is never given its own stylesheet: doing so would wrap the
// style() of any qlementine widget nested under it in a QStyleSheetStyle proxy, breaking that
// widget's own qobject_cast<QlementineStyle*>(style()) — a wrap that a subsequent explicit
// setStyle() call cannot undo, since it too gets intercepted while any ancestor is styled.
oclero::qlementine::QlementineStyle* g_qlementine_style = nullptr;

// QlementineStyle does not expose a getter for the currently applied theme path, so the last
// value we set is tracked here to avoid reapplying it (and re-churning the style's caches) when
// nothing actually changed.
QString g_applied_theme_path;

// Tracks the last-applied ADR-016 accent color so ApplyAppearanceFromSettings() only reapplies
// the (main_window-scoped, not app-wide) stylesheet when the accent actually changed.
std::optional<AccentColor> g_applied_accent_color;

// Loads the bundled Inter font (see constants::kApplicationFontResourcePath) and sets it as the
// application's default font family, so typography doesn't depend on whatever fonts happen to
// already be installed on the host system (issue #182) -- unlike ApplyAppearanceFromSettings()'s
// point-size adjustment below, this only needs to run once, at startup, before QApplication::
// setStyle()/ApplyAppearanceFromSettings() run. This also happens to fix a second, previously
// silent gap: Theme::initializeFonts() (third_party/qlementine/lib/src/style/Theme.cpp) already
// hardcodes QFont("Inter") for its regular/body text whenever a theme (like dark.json) doesn't
// set useSystemFonts=true -- without "Inter" actually registered with Qt, that request has
// always silently fallen back to Qt's default font substitution, on every build. Registering it
// here means qlementine's own font selection resolves to the real thing.
void LoadApplicationFont() {
  const auto font_id =
      QFontDatabase::addApplicationFont(ToQString(constants::kApplicationFontResourcePath));
  if (font_id < 0) {
    // Bundled resource failed to load (shouldn't happen -- it's embedded in the binary, not a
    // filesystem path); fall back to whatever QApplication::font() already resolved to rather
    // than forcing a family name Qt has no matching font for.
    return;
  }

  const auto families = QFontDatabase::applicationFontFamilies(font_id);
  const auto family =
      families.isEmpty() ? ToQString(constants::kApplicationFontFamily) : families.constFirst();

  auto font = QApplication::font();
  font.setFamily(family);
  QApplication::setFont(font);
}

auto ResolveThemePath() -> QString {
  // A Qt resource path (":/...", see constants::kQlementineDarkThemePath) is embedded in the
  // binary itself, so it resolves the same way regardless of CWD or install layout -- no
  // candidate-path guessing needed (unlike ResolveEditorFallbackHtmlPath()/
  // ResolveDefaultEditorDistDirectory(), which guess because their targets are real filesystem
  // trees that can't be embedded as Qt resources).
  const auto theme_path = ToQString(constants::kQlementineDarkThemePath);
  return QFileInfo(theme_path).exists() ? theme_path : QString{};
}

}  // namespace

struct PrompterKeyCache {
  mutable std::mutex mutex;
  std::string api_key;

  auto Get() const -> std::string {
    std::lock_guard lock(mutex);
    return api_key;
  }

  void Set(std::string key) {
    std::lock_guard lock(mutex);
    api_key = std::move(key);
  }

  void Clear() {
    std::lock_guard lock(mutex);
    api_key.clear();
  }
};

namespace {

auto MakePrompterEngineFactory(std::shared_ptr<PrompterKeyCache> key_cache)
    -> prompter::EngineFactory {
  return [key_cache = std::move(key_cache)]() -> std::unique_ptr<prompter::PrompterEngine> {
    const QSettings settings;
    const auto program_settings = ProgramSettings::FromSettings(settings);
    auto endpoint = ai::ChatCompletionsUrl(program_settings.AiBaseUrl());
    const auto suffix = QStringLiteral("/chat/completions");
    if (endpoint.endsWith(suffix)) {
      endpoint.chop(suffix.size());
    }
    const prompter::CloudConfig config{endpoint, program_settings.AiModel(),
                                       QString::fromStdString(key_cache->Get())};
    return prompter::createCloudEngine(config);
  };
}

}  // namespace

auto GetQlementineStyle() -> oclero::qlementine::QlementineStyle* {
  return g_qlementine_style;
}

Application::Application(int& argc, char** argv) : qt_application_(argc, argv) {
  QCoreApplication::setApplicationName(ToQString(constants::kApplicationName));
  QCoreApplication::setApplicationVersion(ToQString(constants::kApplicationVersion));
  QCoreApplication::setOrganizationName(ToQString(constants::kOrganizationName));
  QApplication::setQuitOnLastWindowClosed(true);
  LoadApplicationFont();
  auto* qlementine_style = new oclero::qlementine::QlementineStyle(&qt_application_);
  g_qlementine_style = qlementine_style;
  QApplication::setStyle(qlementine_style);
  // main_window_ (the top-level window) is deliberately never given a stylesheet — see
  // MainWindow::ApplyStylesheetToSafeDescendants()'s comment for why: Qt's QStyleSheetStyle
  // would wrap every descendant's style(), including hand-painted qlementine widgets like
  // edit_mode_switch_, breaking their internal qobject_cast<QlementineStyle*>(style()). Instead
  // MainWindow applies cppwiki.qss (and the ADR-016 accent tint, via MainWindow::
  // ApplyAccentColor()) piecemeal, to specific descendants that aren't on the path up to such
  // widgets. Settings aren't loaded yet at this point — ReloadContext() below populates
  // settings_ and calls ApplyAppearanceFromSettings(), which applies the user's actual accent
  // choice (or the kBlue default for a fresh install) via that path.
  auth_session_manager_ = std::make_unique<auth::AuthSessionManager>(&qt_application_);
  backend_client_ = std::make_unique<backend::BackendClient>(&qt_application_);
  document_sync_service_ = std::make_unique<sync::DocumentSyncService>(&qt_application_);
  plugin_executor_ = std::make_unique<plugins::ThreadExecutor>();
  document_access_ = std::make_unique<storage::RepositoryDocumentAccess>();
  plugin_settings_ = std::make_unique<plugins::QSettingsPluginSettings>();
  plugin_network_ = std::make_unique<plugins::QtNetworkBroker>();
  plugin_log_ = std::make_unique<plugins::SpdlogPluginLog>();
  plugin_credentials_ =
      std::make_unique<auth::KeychainCredentials>(ToQString(constants::kApplicationName));
  plugins::PlatformServices platform_services;
  platform_services.documents = document_access_.get();
  platform_services.settings = plugin_settings_.get();
  platform_services.network = plugin_network_.get();
  platform_services.credentials = plugin_credentials_.get();
  platform_services.log = plugin_log_.get();
  // Match ProgramSettings' default AppDataDirectory layout (~/.local/share/CppWiki on Linux)
  // so connector state lives beside the rest of the application's data.
  auto plugin_data_root = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
  if (!plugin_data_root.isEmpty()) {
    plugin_data_root =
        QDir(plugin_data_root)
            .filePath(ToQString(constants::kApplicationName) + QStringLiteral("/plugins"));
  } else {
    plugin_data_root = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!plugin_data_root.isEmpty()) {
      plugin_data_root = QDir(plugin_data_root).filePath(QStringLiteral("plugins"));
    }
  }
  if (!plugin_data_root.isEmpty()) {
    const auto root = std::filesystem::path(plugin_data_root.toStdString());
    std::error_code error;
    std::filesystem::create_directories(root, error);
    platform_services.plugin_data_root = root;
  }
  plugin_host_ =
      std::make_unique<plugins::PluginHost>(*plugin_executor_, std::move(platform_services));
#if defined(CPPWIKI_ENABLE_CALL_SERVICE)
  call::CallServiceRuntimeOptions call_service_options;
  call_service_options.app_dir =
      std::filesystem::path(QCoreApplication::applicationDirPath().toStdString());
  const auto call_service_error = plugins::RegisterCallServicePlugin(
      *plugin_host_, call::MakeCallServicePluginDependencies(call_service_options));
  if (!call_service_error.empty()) {
    spdlog::error("Could not register the call service plugin: {}", call_service_error);
  }
#endif
  const auto search_error = plugins::RegisterWikiFtsPlugin(*plugin_host_);
  if (!search_error.empty()) {
    spdlog::error("Could not register the wiki search plugin: {}", search_error);
  }
  const auto outline_error = plugins::RegisterOutlineConnectorPlugin(*plugin_host_);
  if (!outline_error.empty()) {
    spdlog::error("Could not register the Outline connector plugin: {}", outline_error);
  }
  const auto calendar_error = plugins::RegisterCalendarPlugin(*plugin_host_);
  if (!calendar_error.empty()) {
    spdlog::error("Could not register the calendar plugin: {}", calendar_error);
  }
  std::vector<std::string> mail_ews_hosts;
  {
    const QSettings plugin_settings;
    const auto ews_url =
        plugin_settings.value(ToQString(plugins::kMailEwsUrlSettingsKey)).toString();
    const auto host = QUrl(ews_url).host().toStdString();
    if (!host.empty()) {
      mail_ews_hosts.push_back(host);
    }
  }
  const auto mail_error = plugins::RegisterMailPlugin(*plugin_host_, mail_ews_hosts);
  if (!mail_error.empty()) {
    spdlog::error("Could not register the mail plugin: {}", mail_error);
  }
  prompter_key_cache_ = std::make_shared<PrompterKeyCache>();
  prompter_key_store_ = std::make_unique<auth::AiApiKeyStore>(
      ToQString(constants::kApplicationName), &qt_application_);
  QObject::connect(prompter_key_store_.get(), &auth::AiApiKeyStore::apiKeyLoaded, &qt_application_,
                   [this](const QString& key) { prompter_key_cache_->Set(key.toStdString()); });
  QObject::connect(prompter_key_store_.get(), &auth::AiApiKeyStore::apiKeyMissing, &qt_application_,
                   [this]() { prompter_key_cache_->Clear(); });
  QObject::connect(prompter_key_store_.get(), &auth::AiApiKeyStore::storageError, &qt_application_,
                   [](const QString& operation, const QString& message) {
                     spdlog::warn(
                         "Could not read the AI provider key for prompter plugins ({}): {}",
                         operation.toStdString(), message.toStdString());
                   });
  prompter_key_store_->Load();
  QObject::connect(auth_session_manager_.get(), &auth::AuthSessionManager::accessTokenChanged,
                   backend_client_.get(), &backend::BackendClient::SetAccessToken);
  QObject::connect(auth_session_manager_.get(), &auth::AuthSessionManager::accessTokenChanged,
                   document_sync_service_.get(), &sync::SyncService::SetAccessToken);
  QObject::connect(
      backend_client_.get(), &backend::BackendClient::syncBootstrapChanged, &qt_application_,
      [this]() {
        if (backend_client_ == nullptr || document_sync_service_ == nullptr) {
          return;
        }
        document_sync_service_->SetBackendBootstrap(backend_client_->CurrentSyncBootstrap());
      });

  // The document kinds themselves are registered before anything runs (see
  // document::DocumentKindRegistry::Default()); their native editors live with the widgets, so
  // they are attached here, before any document is opened.
  gui::RegisterBuiltInDocumentKindEditors();
  plugins::calendar::RegisterCalendarDocumentEditors();

  ReloadContext();

  QObject::connect(&main_window_, &MainWindow::settingsChanged, &qt_application_, [this]() {
    if (!settings_) {
      return;
    }

    const QSettings settings;
    settings_.emplace(ProgramSettings::FromSettings(settings));
    if (prompter_key_store_) {
      prompter_key_store_->Load();
    }
    if (context_) {
      context_->settings = *settings_;
    }
    if (backend_client_) {
      backend_client_->ApplySettings(*settings_);
    }
    if (auth_session_manager_) {
      auth_session_manager_->ApplySettings(*settings_);
    }
    if (document_sync_service_) {
      document_sync_service_->ApplySettings(*settings_);
    }
    ApplyAppearanceFromSettings(*settings_);
  });
}

Application::~Application() {
  if (plugin_host_) {
    plugin_host_->StopAll();
  }
  if (plugin_executor_) {
    plugin_executor_->Stop();
  }
  if (meeting_recorder_) {
    meeting_recorder_->Detach();
  }
}

int Application::Run() {
  main_window_.show();
  if (plugin_host_) {
    plugin_host_->StartAll();
  }
  return qt_application_.exec();
}

void Application::ReloadContext() {
  QSettings settings;
  settings_.emplace(ProgramSettings::FromSettings(settings));
  ApplyAppearanceFromSettings(*settings_);

  // Create document repository using factory (CBLite if available, otherwise file-based)
  auto repository = storage::RepositoryFactory::Create(*settings_);
  if (document_access_) {
    document_access_->SetRepository(repository);
  }
  if (!meeting_recorder_) {
    meeting_recorder_ = std::make_shared<meeting::MeetingRecorder>(repository, "cppwiki-desktop");
    if (plugin_host_ != nullptr && !meeting_recorder_->Attach(plugin_host_->Bus())) {
      spdlog::warn("Could not attach the meeting recorder to the plugin event bus.");
    }
  } else {
    meeting_recorder_->SetRepository(repository);
  }
  if (!prompter_plugins_registered_ && plugin_host_ != nullptr) {
    plugins::LivePrompterPluginDependencies live_dependencies;
    live_dependencies.engine_factory = MakePrompterEngineFactory(prompter_key_cache_);
    const auto live_error =
        plugins::RegisterLivePrompterPlugin(*plugin_host_, std::move(live_dependencies));
    if (!live_error.empty()) {
      spdlog::error("Could not register the live prompter plugin: {}", live_error);
    }
    plugins::MeetingSummaryPluginDependencies summary_dependencies;
    summary_dependencies.recorder = meeting_recorder_;
    summary_dependencies.engine_factory = MakePrompterEngineFactory(prompter_key_cache_);
    const auto summary_error =
        plugins::RegisterMeetingSummaryPlugin(*plugin_host_, std::move(summary_dependencies));
    if (!summary_error.empty()) {
      spdlog::error("Could not register the meeting summary plugin: {}", summary_error);
    }
    prompter_plugins_registered_ = true;
  }
  auth_session_manager_->ApplySettings(*settings_);
  backend_client_->ApplySettings(*settings_);
  document_sync_service_->ApplySettings(*settings_);
  document_sync_service_->SetRepository(repository);

  // Create application context
  context_ = std::make_unique<AppContext>(*settings_, std::move(repository), backend_client_.get(),
                                          auth_session_manager_.get(), document_sync_service_.get(),
                                          plugin_host_.get());

  main_window_.SetContext(context_.get());
}

void Application::ApplyAppearanceFromSettings(const ProgramSettings& settings) {
  // Only touch QApplication::setFont()/QlementineStyle::setThemeJsonPath() when the value
  // actually changes. Both operations invalidate Qt's font/style caches; calling them
  // unconditionally on every settings save (even when nothing about appearance changed)
  // repeatedly churns those caches for no reason and has been a source of teardown crashes.
  //
  // Note: cppwiki.qss (ApplyApplicationStylesheet(), called piecemeal from MainWindow — see
  // MainWindow::ApplyStylesheetToSafeDescendants()) is intentionally NOT reapplied here: it's
  // static content unrelated to ProgramSettings, applied once when MainWindow builds its UI.
  auto font = QApplication::font();
  if (settings.ApplicationFontPointSize() > 0 &&
      font.pointSize() != settings.ApplicationFontPointSize()) {
    font.setPointSize(settings.ApplicationFontPointSize());
    QApplication::setFont(font);
  }

  if (auto* qlementine_style = GetQlementineStyle()) {
    const auto theme_path = ResolveThemePath();
    if (!theme_path.isEmpty() && theme_path != g_applied_theme_path) {
      qlementine_style->setThemeJsonPath(theme_path);
      g_applied_theme_path = theme_path;
    }
  }

  // Unlike the static app/cppwiki.qss content, the ADR-016 accent tint depends on
  // ProgramSettings, so (unlike the app-wide-stylesheet note above) it does need to be
  // reapplied when it changes. MainWindow::ApplyAccentColor() only re-styles the specific safe
  // descendants (see ApplyStylesheetToSafeDescendants()) and repaints collaboration_panel_'s
  // "viewing" tint in code — main_window_ itself is never given a stylesheet, so this can't
  // re-wrap QApplication::style() in a fresh QStyleSheetStyle proxy.
  const auto accent_color = AccentColorFromKey(settings.AccentColorKey());
  if (!g_applied_accent_color.has_value() || *g_applied_accent_color != accent_color) {
    main_window_.ApplyAccentColor(accent_color);
    g_applied_accent_color = accent_color;
  }
}

}  // namespace cppwiki
