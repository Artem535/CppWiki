#ifndef CPPWIKI_SRC_PLUGINS_PLATFORM_SERVICES_H_
#define CPPWIKI_SRC_PLUGINS_PLATFORM_SERVICES_H_

#include <QString>

#include "plugins/api/services.h"

namespace cppwiki::plugins {

// QSettings-backed plugin settings provider. The host's ScopedSettings already adds the
// plugin.<id>. namespace; this provider stores the resulting key verbatim.
class QSettingsPluginSettings final : public IPluginSettings {
 public:
  auto Get(std::string_view key) -> std::optional<std::string> override;
  auto Set(std::string_view key, std::string_view value) -> bool override;
};

// Synchronous HTTP(S) transport for the NetworkBroker facade. The host's ScopedNetwork enforces
// the manifest's host allowlist before this provider sees a request. The provider does not
// authenticate or add credentials; callers pass their own headers.
class QtNetworkBroker final : public INetworkBroker {
 public:
  auto Request(const NetworkRequest& request) -> NetworkResponse override;
};

// spdlog-backed plugin log provider. ScopedLog prefixes the plugin id.
class SpdlogPluginLog final : public IPluginLog {
 public:
  void Write(LogLevel level, std::string_view message) override;
};

}  // namespace cppwiki::plugins

#endif  // CPPWIKI_SRC_PLUGINS_PLATFORM_SERVICES_H_
