#include "app/program_settings.h"

#include <spdlog/spdlog.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <cstdlib>
#include <string_view>

#include "core/constants.h"
#include "core/qt_string.h"

namespace {

auto Require(bool condition, std::string_view message) -> void {
  if (!condition) {
    spdlog::error("FAIL: {}", message);
    std::exit(EXIT_FAILURE);
  }
}

auto TestDefaultSettings() -> void {
  QTemporaryDir temporary_directory;
  Require(temporary_directory.isValid(), "temporary directory should be valid");

  const auto settings_path = temporary_directory.filePath(QStringLiteral("cppwiki-defaults.ini"));
  QSettings settings_file(settings_path, QSettings::IniFormat);
  const auto settings = cppwiki::ProgramSettings::FromSettings(settings_file);

  Require(settings.ApplicationName() == cppwiki::ToQString(cppwiki::constants::kApplicationName),
          "application name should come from constants");
  Require(
      settings.ApplicationVersion() == cppwiki::ToQString(cppwiki::constants::kApplicationVersion),
      "application version should come from constants");
  Require(settings.OrganizationName() == cppwiki::ToQString(cppwiki::constants::kOrganizationName),
          "organization name should come from constants");
  Require(!settings.AppDataDirectory().isEmpty(), "app data directory should not be empty");
  Require(settings.DatabaseDirectory().endsWith(
              cppwiki::ToQString(cppwiki::constants::kDatabaseDirectoryName)),
          "database directory should end with configured directory name");
  Require(settings.EditorDistDirectory().endsWith(QStringLiteral("frontend/editor/dist")),
          "editor dist directory should point to frontend/editor/dist");
  Require(settings.BackendBaseUrl() == QStringLiteral("http://127.0.0.1:8080"),
          "backend url should default to the local server endpoint");
  Require(!settings.BackendEnabled(), "backend should be disabled by default");
  Require(settings.AuthAuthorizationUrl().isEmpty(),
          "auth authorization url should be empty by default");
  Require(settings.AuthTokenUrl().isEmpty(), "auth token url should be empty by default");
  Require(settings.AuthClientId().isEmpty(), "auth client id should be empty by default");
  Require(settings.AuthRedirectUri() == QStringLiteral("http://127.0.0.1:38080/auth/callback"),
          "auth redirect uri should default to the localhost callback");
  Require(!settings.AuthEnabled(), "auth should be disabled by default");
  Require(!settings.SyncEnabled(), "sync should be disabled by default");
  Require(settings.ApplicationFontPointSize() > 0, "font size should be positive");
  Require(
      settings.AccentColorKey() == cppwiki::ToQString(cppwiki::constants::kDefaultAccentColorKey),
      "accent color should default to blue (ADR-016)");
  Require(settings.AiBaseUrl() == cppwiki::ToQString(cppwiki::constants::kAiDefaultBaseUrl),
          "AI provider url should default to the OpenAI-compatible endpoint");
  Require(settings.AiModel() == cppwiki::ToQString(cppwiki::constants::kAiDefaultModel),
          "AI model should default to the shared default model");
  Require(!settings.AiDisableThinking(), "disabling AI thinking should be off by default");
  Require(settings.AiUseBackend(),
          "AI should route through the backend when one is configured by default");
}

auto TestSettingsOverrides() -> void {
  QTemporaryDir temporary_directory;
  Require(temporary_directory.isValid(), "temporary directory should be valid");

  const auto settings_path = temporary_directory.filePath(QStringLiteral("cppwiki-test.ini"));
  QSettings settings(settings_path, QSettings::IniFormat);

  const auto app_data_directory = temporary_directory.filePath(QStringLiteral("app-data"));
  const auto database_directory = temporary_directory.filePath(QStringLiteral("database-override"));
  const auto editor_dist_directory = temporary_directory.filePath(QStringLiteral("editor-dist"));
  const auto backend_base_url = QStringLiteral("http://localhost:9000");
  const auto auth_authorization_url =
      QStringLiteral("https://auth.example/application/o/authorize/");
  const auto auth_token_url = QStringLiteral("https://auth.example/application/o/token/");
  const auto auth_client_id = QStringLiteral("cppwiki-desktop");
  const auto auth_redirect_uri = QStringLiteral("http://127.0.0.1:38080/auth/callback");
  const auto ai_base_url = QStringLiteral("http://127.0.0.1:11434/v1");
  const auto ai_model = QStringLiteral("qwen2.5-coder");

  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsAppDataDirectoryKey),
                    app_data_directory);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsDatabaseDirectoryKey),
                    database_directory);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsEditorDistDirectoryKey),
                    editor_dist_directory);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsBackendBaseUrlKey),
                    backend_base_url);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsBackendEnabledKey), true);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsAuthAuthorizationUrlKey),
                    auth_authorization_url);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsAuthTokenUrlKey),
                    auth_token_url);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsAuthClientIdKey),
                    auth_client_id);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsAuthRedirectUriKey),
                    auth_redirect_uri);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsAuthEnabledKey), true);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsSyncEnabledKey), true);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsApplicationFontPointSizeKey),
                    15);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsAccentColorKey),
                    QStringLiteral("violet"));
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsAiBaseUrlKey), ai_base_url);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsAiModelKey), ai_model);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsAiDisableThinkingKey), true);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsAiUseBackendKey), false);

  const auto program_settings = cppwiki::ProgramSettings::FromSettings(settings);

  Require(program_settings.AppDataDirectory() == app_data_directory,
          "app data directory should be read from QSettings");
  Require(program_settings.DatabaseDirectory() == database_directory,
          "database directory should be read from QSettings");
  // A persisted editorDistDirectory is only a fallback for development builds; a stale/unusable
  // path (this one does not contain index.html) must not shadow the resolved default.
  Require(program_settings.EditorDistDirectory() != editor_dist_directory,
          "an unusable persisted editor dist directory should be ignored");
  Require(program_settings.EditorDistDirectory().endsWith(QStringLiteral("frontend/editor/dist")),
          "editor dist directory should resolve to the source-tree bundle");
  Require(program_settings.BackendBaseUrl() == backend_base_url,
          "backend base url should be read from QSettings");
  Require(program_settings.BackendEnabled(), "backend enabled flag should be read from QSettings");
  Require(program_settings.AuthAuthorizationUrl() == auth_authorization_url,
          "auth authorization url should be read from QSettings");
  Require(program_settings.AuthTokenUrl() == auth_token_url,
          "auth token url should be read from QSettings");
  Require(program_settings.AuthClientId() == auth_client_id,
          "auth client id should be read from QSettings");
  Require(program_settings.AuthRedirectUri() == auth_redirect_uri,
          "auth redirect uri should be read from QSettings");
  Require(program_settings.AuthEnabled(), "auth enabled flag should be read from QSettings");
  Require(program_settings.SyncEnabled(), "sync enabled flag should be read from QSettings");
  Require(program_settings.ApplicationFontPointSize() == 15,
          "font size should be read from QSettings");
  Require(program_settings.AccentColorKey() == QStringLiteral("violet"),
          "accent color should be read from QSettings");
  Require(program_settings.AiBaseUrl() == ai_base_url,
          "AI provider url should be read from QSettings");
  Require(program_settings.AiModel() == ai_model, "AI model should be read from QSettings");
  Require(program_settings.AiDisableThinking(),
          "disable-thinking flag should be read from QSettings");
  Require(!program_settings.AiUseBackend(),
          "backend AI routing flag should be read from QSettings");
}

auto TestSettingsRoundTrip() -> void {
  QTemporaryDir temporary_directory;
  Require(temporary_directory.isValid(), "temporary directory should be valid");

  const auto settings_path = temporary_directory.filePath(QStringLiteral("cppwiki-roundtrip.ini"));
  QSettings settings(settings_path, QSettings::IniFormat);

  const auto app_data_directory =
      temporary_directory.filePath(QStringLiteral("app-data-roundtrip"));
  const auto database_directory =
      temporary_directory.filePath(QStringLiteral("database-roundtrip"));
  const auto editor_dist_directory =
      temporary_directory.filePath(QStringLiteral("editor-dist-roundtrip"));
  const auto backend_base_url = QStringLiteral("https://cppwiki.internal:9443");
  const auto auth_authorization_url =
      QStringLiteral("https://auth.internal/application/o/authorize/");
  const auto auth_token_url = QStringLiteral("https://auth.internal/application/o/token/");
  const auto auth_client_id = QStringLiteral("cppwiki-desktop");
  const auto auth_redirect_uri = QStringLiteral("http://127.0.0.1:38080/auth/callback");

  const cppwiki::ProgramSettings program_settings(
      cppwiki::ToQString(cppwiki::constants::kApplicationName),
      cppwiki::ToQString(cppwiki::constants::kApplicationVersion),
      cppwiki::ToQString(cppwiki::constants::kOrganizationName), app_data_directory,
      database_directory, editor_dist_directory, backend_base_url, true, auth_authorization_url,
      auth_token_url, auth_client_id, auth_redirect_uri, true, false, QString(), true, 15, true,
      true, true, QStringLiteral("http://127.0.0.1:11434/v1"), QStringLiteral("llama3.1"), true,
      QStringLiteral("orange"), false);
  program_settings.SaveToSettings(settings);
  settings.sync();

  const auto reloaded = cppwiki::ProgramSettings::FromSettings(settings);
  Require(reloaded.AppDataDirectory() == app_data_directory,
          "saved app data directory should round-trip through QSettings");
  Require(reloaded.DatabaseDirectory() == database_directory,
          "saved database directory should round-trip through QSettings");
  Require(reloaded.EditorDistDirectory() != editor_dist_directory,
          "a stale persisted editor dist directory should not shadow the resolved bundle");
  Require(reloaded.EditorDistDirectory().endsWith(QStringLiteral("frontend/editor/dist")),
          "reloaded editor dist directory should resolve to the source-tree bundle");
  Require(reloaded.BackendBaseUrl() == backend_base_url,
          "saved backend base url should round-trip through QSettings");
  Require(reloaded.BackendEnabled(),
          "saved backend enabled flag should round-trip through QSettings");
  Require(reloaded.AuthAuthorizationUrl() == auth_authorization_url,
          "saved auth authorization url should round-trip through QSettings");
  Require(reloaded.AuthTokenUrl() == auth_token_url,
          "saved auth token url should round-trip through QSettings");
  Require(reloaded.AuthClientId() == auth_client_id,
          "saved auth client id should round-trip through QSettings");
  Require(reloaded.AuthRedirectUri() == auth_redirect_uri,
          "saved auth redirect uri should round-trip through QSettings");
  Require(reloaded.AuthEnabled(), "saved auth enabled flag should round-trip through QSettings");
  Require(reloaded.SyncEnabled(), "saved sync enabled flag should round-trip through QSettings");
  Require(reloaded.ApplicationFontPointSize() == 15,
          "saved font size should round-trip through QSettings");
  Require(reloaded.AiFeaturesEnabled(),
          "saved AI features enabled flag should round-trip through QSettings");
  Require(reloaded.AiAutocompleteEnabled(),
          "saved AI autocomplete enabled flag should round-trip through QSettings");
  Require(reloaded.AiInlineSuggestionsEnabled(),
          "saved AI inline suggestions enabled flag should round-trip through QSettings");
  Require(reloaded.AccentColorKey() == QStringLiteral("orange"),
          "saved accent color should round-trip through QSettings");
  Require(reloaded.AiBaseUrl() == QStringLiteral("http://127.0.0.1:11434/v1"),
          "saved AI provider url should round-trip through QSettings");
  Require(reloaded.AiModel() == QStringLiteral("llama3.1"),
          "saved AI model should round-trip through QSettings");
  Require(reloaded.AiDisableThinking(),
          "saved disable-thinking flag should round-trip through QSettings");
  Require(!reloaded.AiUseBackend(),
          "saved backend AI routing flag should round-trip through QSettings");
}

auto TestConfiguredEditorDistDirectoryIsUsedWhenValid() -> void {
  QTemporaryDir temporary_directory;
  Require(temporary_directory.isValid(), "temporary directory should be valid");

  const auto editor_dist_directory = temporary_directory.filePath(QStringLiteral("bundle"));
  Require(QDir().mkpath(editor_dist_directory), "editor bundle directory should be created");
  QFile index_file(QDir(editor_dist_directory).filePath(QStringLiteral("index.html")));
  Require(index_file.open(QIODevice::WriteOnly), "editor bundle index.html should be writable");
  index_file.write("<html></html>");
  index_file.close();

  const auto settings_path =
      temporary_directory.filePath(QStringLiteral("cppwiki-editor-dist.ini"));
  QSettings settings(settings_path, QSettings::IniFormat);
  settings.setValue(cppwiki::ToQString(cppwiki::constants::kSettingsEditorDistDirectoryKey),
                    editor_dist_directory);
  settings.sync();

  const auto program_settings = cppwiki::ProgramSettings::FromSettings(settings);
  Require(program_settings.EditorDistDirectory() == editor_dist_directory,
          "a valid configured editor dist directory should still be honoured by dev builds");
}

// issue #157: ToJson()/FromJson() cover every exportable field but never the three path fields
// or the app-identity fields, since those are machine/install-specific (paths) or build-time
// constants (identity), not user preferences to carry between machines.
auto TestToJsonExcludesPathsAndIdentity() -> void {
  const cppwiki::ProgramSettings settings(
      cppwiki::ToQString(cppwiki::constants::kApplicationName),
      cppwiki::ToQString(cppwiki::constants::kApplicationVersion),
      cppwiki::ToQString(cppwiki::constants::kOrganizationName), QStringLiteral("/some/app-data"),
      QStringLiteral("/some/database"), QStringLiteral("/some/editor-dist"),
      QStringLiteral("https://cppwiki.internal:9443"), true,
      QStringLiteral("https://auth.internal/o/authorize/"),
      QStringLiteral("https://auth.internal/o/token/"), QStringLiteral("cppwiki-desktop"),
      QStringLiteral("http://127.0.0.1:38080/auth/callback"), true, false, QString(), true, 15,
      true, true, true, QStringLiteral("https://ai.example/v1"), QStringLiteral("my-model"), true,
      QStringLiteral("orange"), false);

  const auto json = settings.ToJson();

  Require(!json.contains(QStringLiteral("appDataDirectory")),
          "exported JSON should not contain the app data directory path");
  Require(!json.contains(QStringLiteral("databaseDirectory")),
          "exported JSON should not contain the database directory path");
  Require(!json.contains(QStringLiteral("editorDistDirectory")),
          "exported JSON should not contain the editor dist directory path");
  Require(json.value(QStringLiteral("backendBaseUrl")).toString() == settings.BackendBaseUrl(),
          "exported JSON should contain the backend base url");
  Require(json.value(QStringLiteral("accentColorKey")).toString() == settings.AccentColorKey(),
          "exported JSON should contain the accent color key");
  Require(json.value(QStringLiteral("aiBaseUrl")).toString() == settings.AiBaseUrl(),
          "exported JSON should contain the AI provider url");
  Require(json.value(QStringLiteral("aiModel")).toString() == settings.AiModel(),
          "exported JSON should contain the AI model");
  Require(json.value(QStringLiteral("aiDisableThinking")).toBool() == settings.AiDisableThinking(),
          "exported JSON should contain the disable-thinking flag");
  Require(json.value(QStringLiteral("aiUseBackend")).toBool() == settings.AiUseBackend(),
          "exported JSON should contain the backend AI routing flag");
}

// A full export/import round trip (through the same base settings, as SettingsDialog does) should
// reproduce every exportable field exactly, while path/identity fields keep coming from the base
// regardless of what's in the JSON.
auto TestExportImportRoundTrip() -> void {
  const cppwiki::ProgramSettings original(
      cppwiki::ToQString(cppwiki::constants::kApplicationName),
      cppwiki::ToQString(cppwiki::constants::kApplicationVersion),
      cppwiki::ToQString(cppwiki::constants::kOrganizationName), QStringLiteral("/keep/app-data"),
      QStringLiteral("/keep/database"), QStringLiteral("/keep/editor-dist"),
      QStringLiteral("https://cppwiki.internal:9443"), true,
      QStringLiteral("https://auth.internal/o/authorize/"),
      QStringLiteral("https://auth.internal/o/token/"), QStringLiteral("cppwiki-desktop"),
      QStringLiteral("http://127.0.0.1:38080/auth/callback"), true, true,
      QStringLiteral("demo-alice"), true, 17, true, true, true,
      QStringLiteral("https://ai.example/v1"), QStringLiteral("my-model"), true,
      QStringLiteral("green"), false);

  const auto imported = cppwiki::ProgramSettings::FromJson(original.ToJson(), original);

  Require(imported.AppDataDirectory() == original.AppDataDirectory(),
          "import should keep the base app data directory");
  Require(imported.DatabaseDirectory() == original.DatabaseDirectory(),
          "import should keep the base database directory");
  Require(imported.EditorDistDirectory() == original.EditorDistDirectory(),
          "import should keep the base editor dist directory");
  Require(imported.BackendBaseUrl() == original.BackendBaseUrl(),
          "backend base url should round-trip through export/import");
  Require(imported.BackendEnabled() == original.BackendEnabled(),
          "backend enabled flag should round-trip through export/import");
  Require(imported.AuthAuthorizationUrl() == original.AuthAuthorizationUrl(),
          "auth authorization url should round-trip through export/import");
  Require(imported.AuthTokenUrl() == original.AuthTokenUrl(),
          "auth token url should round-trip through export/import");
  Require(imported.AuthClientId() == original.AuthClientId(),
          "auth client id should round-trip through export/import");
  Require(imported.AuthRedirectUri() == original.AuthRedirectUri(),
          "auth redirect uri should round-trip through export/import");
  Require(imported.AuthEnabled() == original.AuthEnabled(),
          "auth enabled flag should round-trip through export/import");
  Require(imported.DemoCollaborationEnabled() == original.DemoCollaborationEnabled(),
          "demo collaboration enabled flag should round-trip through export/import");
  Require(imported.DemoCollaborationUserId() == original.DemoCollaborationUserId(),
          "demo collaboration user id should round-trip through export/import");
  Require(imported.SyncEnabled() == original.SyncEnabled(),
          "sync enabled flag should round-trip through export/import");
  Require(imported.ApplicationFontPointSize() == original.ApplicationFontPointSize(),
          "font size should round-trip through export/import");
  Require(imported.AiFeaturesEnabled() == original.AiFeaturesEnabled(),
          "AI features enabled flag should round-trip through export/import");
  Require(imported.AiAutocompleteEnabled() == original.AiAutocompleteEnabled(),
          "AI autocomplete enabled flag should round-trip through export/import");
  Require(imported.AiInlineSuggestionsEnabled() == original.AiInlineSuggestionsEnabled(),
          "AI inline suggestions enabled flag should round-trip through export/import");
  Require(imported.AccentColorKey() == original.AccentColorKey(),
          "accent color should round-trip through export/import");
  Require(imported.AiBaseUrl() == original.AiBaseUrl(),
          "AI provider url should round-trip through export/import");
  Require(imported.AiModel() == original.AiModel(),
          "AI model should round-trip through export/import");
  Require(imported.AiDisableThinking() == original.AiDisableThinking(),
          "disable-thinking flag should round-trip through export/import");
  Require(imported.AiUseBackend() == original.AiUseBackend(),
          "backend AI routing flag should round-trip through export/import");
}

// A partial/hand-edited import file shouldn't reset fields it doesn't mention -- each missing key
// should fall back to the base settings' current value rather than a hardcoded default.
auto TestFromJsonMissingFieldsFallBackToBase() -> void {
  const cppwiki::ProgramSettings base(
      cppwiki::ToQString(cppwiki::constants::kApplicationName),
      cppwiki::ToQString(cppwiki::constants::kApplicationVersion),
      cppwiki::ToQString(cppwiki::constants::kOrganizationName), QStringLiteral("/base/app-data"),
      QStringLiteral("/base/database"), QStringLiteral("/base/editor-dist"),
      QStringLiteral("https://base.example:9443"), true,
      QStringLiteral("https://base.example/authorize/"),
      QStringLiteral("https://base.example/token/"), QStringLiteral("base-client"),
      QStringLiteral("http://127.0.0.1:38080/auth/callback"), true, false, QString(), true, 13,
      true, true, true, QStringLiteral("https://base.example/v1"), QStringLiteral("base-model"),
      true, QStringLiteral("violet"), false);

  const QJsonObject partial{{QStringLiteral("accentColorKey"), QStringLiteral("blue")}};
  const auto imported = cppwiki::ProgramSettings::FromJson(partial, base);

  Require(imported.AccentColorKey() == QStringLiteral("blue"),
          "the one field present in the partial import should be applied");
  Require(imported.BackendBaseUrl() == base.BackendBaseUrl(),
          "fields missing from a partial import should fall back to the base value");
  Require(imported.ApplicationFontPointSize() == base.ApplicationFontPointSize(),
          "font size missing from a partial import should fall back to the base value");
  Require(imported.AiFeaturesEnabled() == base.AiFeaturesEnabled(),
          "AI features flag missing from a partial import should fall back to the base value");
  Require(imported.AiBaseUrl() == base.AiBaseUrl(),
          "AI provider url missing from a partial import should fall back to the base value");
  Require(imported.AiModel() == base.AiModel(),
          "AI model missing from a partial import should fall back to the base value");
  Require(imported.AiDisableThinking() == base.AiDisableThinking(),
          "disable-thinking flag missing from a partial import should fall back to the base value");
  Require(
      imported.AiUseBackend() == base.AiUseBackend(),
      "backend AI routing flag missing from a partial import should fall back to the base value");
}

}  // namespace

auto main(int argc, char* argv[]) -> int {
  QCoreApplication application(argc, argv);
  QCoreApplication::setApplicationName(cppwiki::ToQString(cppwiki::constants::kApplicationName));
  QCoreApplication::setApplicationVersion(
      cppwiki::ToQString(cppwiki::constants::kApplicationVersion));
  QCoreApplication::setOrganizationName(cppwiki::ToQString(cppwiki::constants::kOrganizationName));

  TestDefaultSettings();
  TestSettingsOverrides();
  TestConfiguredEditorDistDirectoryIsUsedWhenValid();
  TestSettingsRoundTrip();
  TestToJsonExcludesPathsAndIdentity();
  TestExportImportRoundTrip();
  TestFromJsonMissingFieldsFallBackToBase();

  spdlog::info("cppwiki_program_settings_tests passed");
  return EXIT_SUCCESS;
}
