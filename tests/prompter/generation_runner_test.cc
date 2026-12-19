#include "prompter/generation_runner.h"

#include <QByteArray>
#include <QJsonValue>
#include <QString>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#include "prompter/prompter_engine.h"
#include "prompter/prompter_pipeline.h"

namespace {

namespace prompter = cppwiki::prompter;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

struct EngineState {
  std::mutex mutex;
  std::condition_variable condition;
  bool block = false;
  bool started = false;
  bool cancelled = false;
  std::atomic<int> calls{0};
  std::atomic<int> finished{0};
};

class GenEngine final : public prompter::PrompterEngine {
 public:
  explicit GenEngine(std::shared_ptr<EngineState> state) : state_(std::move(state)) {}

  auto generate(const QString&, const QByteArray&, const QByteArray&) -> QJsonValue override {
    ++state_->calls;
    {
      std::unique_lock lock(state_->mutex);
      state_->started = true;
      state_->condition.notify_all();
      if (state_->block) {
        state_->condition.wait(lock, [this] { return state_->cancelled; });
        ++state_->finished;
        throw prompter::PipelineError("cancelled");
      }
    }
    ++state_->finished;
    return QJsonValue(QStringLiteral("ok"));
  }

  void cancel() override {
    {
      std::lock_guard lock(state_->mutex);
      state_->cancelled = true;
    }
    state_->condition.notify_all();
  }

 private:
  std::shared_ptr<EngineState> state_;
};

auto WaitFor(const std::function<bool()>& predicate) -> bool {
  for (int attempt = 0; attempt < 500; ++attempt) {
    if (predicate()) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return false;
}

void TestStartingANewRunCancelsTheOldGeneration() {
  auto state = std::make_shared<EngineState>();
  state->block = true;
  prompter::GenerationRunner runner(
      [state] { return std::make_unique<GenEngine>(state); });

  std::atomic<int> first_results{0};
  const auto first_generation = runner.Start(
      [](prompter::PrompterEngine& engine) { return engine.generate(QString(), QByteArray(), QByteArray()); },
      [&first_results](std::uint64_t, const QJsonValue&, const std::string&) { ++first_results; });
  {
    std::unique_lock lock(state->mutex);
    Require(state->condition.wait_for(lock, std::chrono::seconds(5),
                                      [&] { return state->started; }),
            "the first run should start");
  }
  {
    std::lock_guard lock(state->mutex);
    state->block = false;
  }

  std::atomic<int> second_results{0};
  QString second_value;
  std::mutex result_mutex;
  const auto second_generation = runner.Start(
      [](prompter::PrompterEngine& engine) { return engine.generate(QString(), QByteArray(), QByteArray()); },
      [&](std::uint64_t, const QJsonValue& value, const std::string& error) {
        Require(error.empty(), "the second run should not fail");
        std::lock_guard lock(result_mutex);
        second_value = value.toString();
        ++second_results;
      });
  Require(WaitFor([&] { return second_results.load() == 1; }),
          "the second run should deliver its result");
  Require(second_generation > first_generation, "generations should advance");
  Require(first_results.load() == 0,
          "a cancelled older generation must never deliver its result");
  {
    std::lock_guard lock(result_mutex);
    Require(second_value == QStringLiteral("ok"), "the current generation should deliver its value");
  }
  Require(runner.CurrentGeneration() == second_generation,
          "the current generation should be the latest run");
}

void TestCancelSuppressesTheResult() {
  auto state = std::make_shared<EngineState>();
  state->block = true;
  prompter::GenerationRunner runner(
      [state] { return std::make_unique<GenEngine>(state); });
  std::atomic<int> results{0};
  runner.Start(
      [](prompter::PrompterEngine& engine) { return engine.generate(QString(), QByteArray(), QByteArray()); },
      [&results](std::uint64_t, const QJsonValue&, const std::string&) { ++results; });
  {
    std::unique_lock lock(state->mutex);
    Require(state->condition.wait_for(lock, std::chrono::seconds(5),
                                      [&] { return state->started; }),
            "the cancelled run should start");
  }
  runner.Cancel();
  Require(WaitFor([&] { return state->finished.load() == 1; }),
          "cancel should abort the running engine");
  Require(!WaitFor([&] { return results.load() != 0; }),
          "a cancelled generation must not deliver a result");
}

}  // namespace

int main() {
  TestStartingANewRunCancelsTheOldGeneration();
  TestCancelSuppressesTheResult();
  std::cout << "generation runner tests passed\n";
  return EXIT_SUCCESS;
}
