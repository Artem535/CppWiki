#include "app/plugin_view_context.h"

#include <utility>

#include "plugins/display_registry.h"

namespace cppwiki::app {

PluginViewContext::PluginViewContext(std::string plugin_id, std::string contribution_id,
                                     plugins::UiRegistry* ui_registry,
                                     std::string web_asset_directory)
    : plugin_id_(std::move(plugin_id)),
      contribution_id_(std::move(contribution_id)),
      ui_registry_(ui_registry),
      web_asset_directory_(std::move(web_asset_directory)) {}

auto PluginViewContext::PluginId() const -> std::string_view {
  return plugin_id_;
}

auto PluginViewContext::ContributionId() const -> std::string_view {
  return contribution_id_;
}

auto PluginViewContext::ThemeToken(std::string_view name) const -> std::string {
  (void)name;
  return {};
}

auto PluginViewContext::WebAssetDirectory() const -> std::string {
  return web_asset_directory_;
}

auto PluginViewContext::RunCommand(std::string_view command, std::string_view argument) -> bool {
  (void)command;
  (void)argument;
  return false;
}

auto PluginViewContext::SetSurface(const plugins::SurfaceNode& surface) -> bool {
  if (ui_registry_ == nullptr) {
    return false;
  }
  return ui_registry_->UpdateSurface(plugin_id_, contribution_id_, surface);
}

}  // namespace cppwiki::app
