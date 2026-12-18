#include "call/sherpa_engine_factory.h"

#include <cstdlib>
#include <exception>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "transcription/model_locator.h"
#include "transcription/sherpa_backend.h"
#include "transcription/transcription_engine.h"

namespace cppwiki::call {
namespace {

// Model roots can contain a user name; never echo them back through a user-visible error.
auto SanitizeLoadError(std::string text, const std::vector<std::filesystem::path>& roots)
    -> std::string {
  for (const auto& root : roots) {
    if (root.empty()) {
      continue;
    }
    for (const auto& form : {root.string(), root.generic_string()}) {
      std::size_t position = 0;
      while (!form.empty() && (position = text.find(form, position)) != std::string::npos) {
        text.erase(position, form.size());
      }
    }
  }
  return text;
}

}  // namespace

auto MakeSherpaEngineFactory(std::filesystem::path app_dir,
                             transcription::TranscriptionTuning tuning)
    -> CallService::EngineFactory {
  return [app_dir = std::move(app_dir), tuning = tuning.clamped()](
             transcription::EngineCallbacks callbacks,
             std::string* error) -> std::shared_ptr<transcription::TranscriptionEngine> {
    auto fail = [error](std::string message) {
      if (error != nullptr) {
        *error = std::move(message);
      }
      return std::shared_ptr<transcription::TranscriptionEngine>();
    };

    const char* environment = std::getenv("CPPWIKI_MODELS_DIR");
    const std::string env_override = environment != nullptr ? environment : "";
    const std::vector<std::filesystem::path> roots = {
        app_dir, app_dir.parent_path(), std::filesystem::path(env_override),
        std::filesystem::path(env_override).parent_path()};

    try {
      const auto located =
          transcription::locateModels(app_dir, transcription::currentPlatform(), env_override);
      if (!located.paths) {
        return fail(located.error.empty() ? "Transcription models are not installed."
                                          : located.error);
      }

      auto recognizer = transcription::makeSherpaRecognizer(*located.paths, tuning.numThreads);
      if (!recognizer) {
        return fail("The speech recogniser could not be created.");
      }
      auto vad_factory = transcription::makeSherpaVadFactory(*located.paths, tuning);
      // Probe once so a corrupt VAD model fails before recording starts.
      if (!vad_factory || !vad_factory()) {
        return fail("The voice activity model could not be created.");
      }
      return std::make_shared<transcription::TranscriptionEngine>(
          std::move(vad_factory), std::move(recognizer), std::move(callbacks));
    } catch (const std::exception& exception) {
      return fail("Speech model load failed: " + SanitizeLoadError(exception.what(), roots));
    } catch (...) {
      return fail("Speech model load failed.");
    }
  };
}

}  // namespace cppwiki::call
