#ifndef CPPWIKI_SRC_APP_PLUGIN_VIEW_CONTEXT_H_
#define CPPWIKI_SRC_APP_PLUGIN_VIEW_CONTEXT_H_

#include <memory>
#include <string>

#include "plugins/api/ui.h"

namespace cppwiki::plugins {
class UiRegistry;
}

namespace cppwiki::app {

// Host-side IViewContext implementation for native plugin views created by the desktop shell.
// The calendar view currently only needs the identity; SetSurface is wired so future native
// views can publish declarative content through the same registry.
class PluginViewContext final : public plugins::IViewContext {
 public:
  PluginViewContext(std::string plugin_id, std::string contribution_id,
                    plugins::UiRegistry* ui_registry,
                    std::string web_asset_directory = std::string());

  [[nodiscard]] auto PluginId() const -> std::string_view override;
  [[nodiscard]] auto ContributionId() const -> std::string_view override;
  [[nodiscard]] auto ThemeToken(std::string_view name) const -> std::string override;
  [[nodiscard]] auto WebAssetDirectory() const -> std::string override;
  auto RunCommand(std::string_view command, std::string_view argument) -> bool override;
  auto SetSurface(const plugins::SurfaceNode& surface) -> bool override;

 private:
  std::string plugin_id_;
  std::string contribution_id_;
  plugins::UiRegistry* ui_registry_ = nullptr;
  std::string web_asset_directory_;
};

}  // namespace cppwiki::app

#endif  // CPPWIKI_SRC_APP_PLUGIN_VIEW_CONTEXT_H_
