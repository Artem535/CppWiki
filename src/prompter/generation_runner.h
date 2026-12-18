#ifndef CPPWIKI_SRC_PROMPTER_GENERATION_RUNNER_H_
#define CPPWIKI_SRC_PROMPTER_GENERATION_RUNNER_H_

#include <QJsonValue>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace cppwiki::prompter {

class PrompterEngine;

// One engine instance per run, so a run's cancellation cannot affect a newer generation.
using EngineFactory = std::function<std::unique_ptr<PrompterEngine>()>;

// Runs one model request at a time on a private worker thread. Starting a new run increments the
// generation, cancels the current engine and replaces the pending job; a result from any older
// generation is never delivered. This is the plugin layer's generation-based cancellation
// contract.
class GenerationRunner final {
 public:
  using Job = std::function<QJsonValue(PrompterEngine&)>;
  using ResultHandler = std::function<void(std::uint64_t generation, const QJsonValue& value,
                                           const std::string& error)>;

  explicit GenerationRunner(EngineFactory factory);
  GenerationRunner(const GenerationRunner&) = delete;
  GenerationRunner& operator=(const GenerationRunner&) = delete;
  ~GenerationRunner();

  // Starts a new generation with its own result handler. The returned id identifies this run and
  // is delivered with its result. The handler runs only while this generation is current.
  auto Start(Job job, ResultHandler on_result) -> std::uint64_t;
  void Cancel();
  [[nodiscard]] auto CurrentGeneration() const -> std::uint64_t;

 private:
  struct State;
  std::shared_ptr<State> state_;
};

}  // namespace cppwiki::prompter

#endif  // CPPWIKI_SRC_PROMPTER_GENERATION_RUNNER_H_
