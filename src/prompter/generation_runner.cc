#include "prompter/generation_runner.h"

#include <QJsonValue>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "prompter/prompter_engine.h"

namespace cppwiki::prompter {

struct GenerationRunner::State {
  struct PendingJob {
    std::uint64_t generation = 0;
    Job job;
    ResultHandler on_result;
  };

  EngineFactory factory;
  std::mutex mutex;
  std::condition_variable condition;
  std::deque<PendingJob> pending;
  std::shared_ptr<PrompterEngine> engine;
  std::uint64_t generation = 0;
  bool stopping = false;
  std::thread thread;

  void Run() {
    for (;;) {
      PendingJob job;
      {
        std::unique_lock lock(mutex);
        condition.wait(lock, [this] { return stopping || !pending.empty(); });
        if (stopping && pending.empty()) {
          return;
        }
        job = std::move(pending.front());
        pending.pop_front();
        if (job.generation != generation) {
          continue;
        }
      }

      std::unique_ptr<PrompterEngine> created;
      if (factory) {
        created = factory();
      }
      if (created == nullptr) {
        Deliver(job, QJsonValue(), "No prompter engine is configured.");
        continue;
      }

      auto engine = std::shared_ptr<PrompterEngine>(std::move(created));
      {
        std::lock_guard lock(mutex);
        if (job.generation != generation || stopping) {
          continue;
        }
        this->engine = engine;
      }

      QJsonValue value;
      std::string error;
      try {
        value = job.job(*engine);
      } catch (const std::exception& exception) {
        error = exception.what();
      } catch (...) {
        error = "The prompter engine failed.";
      }

      {
        std::lock_guard lock(mutex);
        if (this->engine == engine) {
          this->engine.reset();
        }
      }
      Deliver(job, value, error);
    }
  }

  void Deliver(const PendingJob& job, const QJsonValue& value, const std::string& error) {
    ResultHandler handler;
    {
      std::lock_guard lock(mutex);
      if (job.generation != generation || stopping) {
        return;
      }
      handler = job.on_result;
    }
    if (handler) {
      try {
        handler(job.generation, value, error);
      } catch (...) {
        // A result consumer must not terminate the worker thread.
      }
    }
  }
};

GenerationRunner::GenerationRunner(EngineFactory factory) : state_(std::make_shared<State>()) {
  state_->factory = std::move(factory);
  state_->thread = std::thread([state = state_] { state->Run(); });
}

GenerationRunner::~GenerationRunner() {
  std::shared_ptr<PrompterEngine> engine;
  {
    std::lock_guard lock(state_->mutex);
    state_->stopping = true;
    state_->pending.clear();
    engine = state_->engine;
  }
  if (engine) {
    engine->cancel();
  }
  state_->condition.notify_all();
  if (state_->thread.joinable()) {
    state_->thread.join();
  }
}

auto GenerationRunner::Start(Job job, ResultHandler on_result) -> std::uint64_t {
  std::uint64_t generation = 0;
  std::shared_ptr<PrompterEngine> engine;
  {
    std::lock_guard lock(state_->mutex);
    ++state_->generation;
    generation = state_->generation;
    state_->pending.clear();
    state_->pending.push_back(State::PendingJob{
        .generation = generation, .job = std::move(job), .on_result = std::move(on_result)});
    engine = state_->engine;
  }
  if (engine) {
    engine->cancel();
  }
  state_->condition.notify_all();
  return generation;
}

void GenerationRunner::Cancel() {
  std::shared_ptr<PrompterEngine> engine;
  {
    std::lock_guard lock(state_->mutex);
    ++state_->generation;
    state_->pending.clear();
    engine = state_->engine;
  }
  if (engine) {
    engine->cancel();
  }
  state_->condition.notify_all();
}

auto GenerationRunner::CurrentGeneration() const -> std::uint64_t {
  std::lock_guard lock(state_->mutex);
  return state_->generation;
}

}  // namespace cppwiki::prompter
