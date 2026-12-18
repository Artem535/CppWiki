#ifndef CPPWIKI_SRC_CALL_SHERPA_ENGINE_FACTORY_H_
#define CPPWIKI_SRC_CALL_SHERPA_ENGINE_FACTORY_H_

#include <filesystem>

#include "call/call_service.h"
#include "transcription/transcription_tuning.h"

namespace cppwiki::call {

// Builds the production engine factory: locates the GigaAM v3/Silero models (CPPWIKI_MODELS_DIR,
// the installed share/cppwiki/models location, then the build-tree models directory), creates the
// sherpa-onnx recogniser and VAD, and returns a ready TranscriptionEngine for the callback pair.
// `app_dir` is the directory locateModels starts its lookup from.
[[nodiscard]] auto MakeSherpaEngineFactory(std::filesystem::path app_dir,
                                           transcription::TranscriptionTuning tuning = {})
    -> CallService::EngineFactory;

}  // namespace cppwiki::call

#endif  // CPPWIKI_SRC_CALL_SHERPA_ENGINE_FACTORY_H_
