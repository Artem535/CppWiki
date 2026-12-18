#ifndef CPPWIKI_SRC_PLUGINS_LIVE_PROMPTER_LIVE_PROMPTER_PLUGIN_H_
#define CPPWIKI_SRC_PLUGINS_LIVE_PROMPTER_LIVE_PROMPTER_PLUGIN_H_

#include <QJsonValue>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "plugins/api/plugin.h"
#include "plugins/api/ui.h"
#include "plugins/live_prompter/prompter_panel.h"
#include "prompter/generation_runner.h"

class QWidget;

namespace cppwiki::plugins {

class PluginHost;

// Queue/backpressure policy declared by the live prompter:
//   * the phrase-event handler only appends to a bounded FIFO, never waits for a model;
//   * when the FIFO is full the oldest phrase is dropped (newest wins) and counted;
//   * up to `batch_size` phrases or `batch_delay` of speech form one run;
//   * hints accumulate up to `max_hints`, then the oldest hint is dropped.
// Generation ids keep a cancelled/restarted run from overwriting newer hints.
struct LivePrompterPluginDependencies {
  prompter::EngineFactory engine_factory;
  std::size_t queue_capacity = 256;
  std::size_t batch_size = 6;
  std::size_t max_hints = 20;
  std::chrono::milliseconds batch_delay{300};
};

class LivePrompterPlugin final : public IViewPlugin {
 public:
  explicit LivePrompterPlugin(LivePrompterPluginDependencies dependencies);
  LivePrompterPlugin(const LivePrompterPlugin&) = delete;
  auto operator=(const LivePrompterPlugin&) -> LivePrompterPlugin& = delete;
  ~LivePrompterPlugin() override;

  auto Start(IPluginContext& context) -> bool override;
  void Stop() override;
  auto CreateView(IViewContext& context) -> QWidget* override;

  // Observability for tests and host diagnostics.
  [[nodiscard]] auto Hints() const -> std::vector<PrompterHint>;
  [[nodiscard]] auto DroppedPhraseCount() const -> std::uint64_t;
  [[nodiscard]] auto ActiveCallId() const -> std::string;

 private:
  struct SharedState;

  void BatcherLoop();
  void HandlePhrase(std::string_view payload);
  void HandleState(std::string_view payload);
  void HandleCommand(std::string_view payload);
  void HandleResult(const std::string& call_id, std::uint64_t run_generation,
                    const QJsonValue& value, const std::string& error);
  void PublishHintsLocked(const std::string& call_id, std::uint64_t run_generation);

  LivePrompterPluginDependencies dependencies_;
  IPluginContext* context_ = nullptr;
  std::shared_ptr<SharedState> state_;
  std::unique_ptr<prompter::GenerationRunner> runner_;
  std::thread batcher_;
  std::uint64_t phrase_subscription_ = 0;
  std::uint64_t state_subscription_ = 0;
  std::uint64_t command_subscription_ = 0;
};

// Registers the live-prompter view-plugin manifest and factory. Returns an empty string on
// success.
[[nodiscard]] auto RegisterLivePrompterPlugin(PluginHost& host,
                                              LivePrompterPluginDependencies dependencies)
    -> std::string;

}  // namespace cppwiki::plugins

#endif  // CPPWIKI_SRC_PLUGINS_LIVE_PROMPTER_LIVE_PROMPTER_PLUGIN_H_
