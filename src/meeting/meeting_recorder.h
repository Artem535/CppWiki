#ifndef CPPWIKI_SRC_MEETING_MEETING_RECORDER_H_
#define CPPWIKI_SRC_MEETING_MEETING_RECORDER_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "document/meeting_document_schema.h"
#include "storage/local_document_repository.h"

namespace cppwiki::plugins {
class EventBus;
}

namespace cppwiki::meeting {

struct MeetingStartInfo {
  std::string call_id;
  std::string workspace_id;
  std::string title;
};

// Persists one meeting document per call: the meeting metadata and transcript live in the
// document's raw snapshot, and the typed meeting properties mirror them in the knowledge store.
// The document is written through the normal repository path, so it participates in sync,
// conflict handling and workspace export like any other document.
class MeetingRecorder final {
 public:
  using Clock = std::function<std::string()>;

  explicit MeetingRecorder(std::shared_ptr<storage::LocalDocumentRepository> repository,
                           std::string author_id, Clock clock = {});
  MeetingRecorder(const MeetingRecorder&) = delete;
  auto operator=(const MeetingRecorder&) -> MeetingRecorder& = delete;
  ~MeetingRecorder();

  // Swaps the repository used for subsequent writes (after an application settings change).
  void SetRepository(std::shared_ptr<storage::LocalDocumentRepository> repository);

  // Subscribes to meeting.call.state.v1 and meeting.transcript.phrase.v1 on `bus`. The bus must
  // outlive this recorder; call Detach() (or destroy the recorder) first otherwise.
  auto Attach(plugins::EventBus& bus) -> bool;
  void Detach();

  // Typed API used by tests and by callers that already have call events. Returns false and fills
  // `error` when the repository rejects the write.
  auto BeginCall(const MeetingStartInfo& start, std::string* error) -> bool;
  auto AppendPhrase(const std::string& call_id, const document::MeetingTranscriptPhrase& phrase,
                    std::string* error = nullptr) -> bool;
  auto SetState(const std::string& call_id, document::MeetingLifecycleState state,
                const std::string& reason = {}, std::string* error = nullptr) -> bool;

  // Attaches a completed format-2 summary to a completed meeting. The summary's citations must
  // resolve to stored transcript phrases. Replacing a previous summary is allowed (a successful
  // re-run); a stale or cancelled run simply never calls this method.
  auto SetSummary(const std::string& call_id, const QJsonObject& summary,
                  std::string* error = nullptr) -> bool;

  [[nodiscard]] auto DocumentIdForCall(const std::string& call_id) const
      -> std::optional<std::string>;

 private:
  class Impl;
  std::shared_ptr<Impl> impl_;
};

}  // namespace cppwiki::meeting

#endif  // CPPWIKI_SRC_MEETING_MEETING_RECORDER_H_
