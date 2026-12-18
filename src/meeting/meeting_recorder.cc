#include "meeting/meeting_recorder.h"

#include <spdlog/spdlog.h>

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QUuid>
#include <algorithm>
#include <cstdint>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "call/call_events.h"
#include "document/document_kind_registry.h"
#include "document/meeting_document_schema.h"
#include "knowledge/knowledge_record.h"
#include "plugins/event_bus.h"

namespace cppwiki::meeting {
namespace {

constexpr std::string_view kDefaultWorkspace = "default";
constexpr std::string_view kDefaultAuthor = "meeting-recorder";

auto NowUtc() -> std::string {
  return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
}

auto NewId() -> std::string {
  return QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
}

auto ReadString(const QJsonValue& value) -> std::string {
  return value.isString() ? value.toString().toStdString() : std::string();
}

auto ReadInt64(const QJsonValue& value, std::int64_t* out) -> bool {
  if (!value.isDouble()) {
    return false;
  }
  const qint64 integer = value.toInteger();
  if (static_cast<double>(integer) != value.toDouble()) {
    return false;
  }
  *out = static_cast<std::int64_t>(integer);
  return true;
}

auto SameValues(const std::vector<std::string>& lhs, const std::vector<std::string>& rhs) -> bool {
  return lhs == rhs;
}

}  // namespace

class MeetingRecorder::Impl final : public std::enable_shared_from_this<Impl> {
 public:
  Impl(std::shared_ptr<storage::LocalDocumentRepository> repository, std::string author_id,
       Clock clock)
      : repository_(std::move(repository)),
        author_id_(author_id.empty() ? std::string(kDefaultAuthor) : std::move(author_id)),
        clock_(std::move(clock)) {}

  struct ActiveMeeting {
    std::string page_id;
    document::MeetingDocument document;
    document::PageMetadata metadata;
    bool finalized = false;
  };

  void SetRepository(std::shared_ptr<storage::LocalDocumentRepository> repository) {
    std::lock_guard lock(mutex_);
    repository_ = std::move(repository);
  }

  auto Attach(plugins::EventBus& bus) -> bool {
    std::lock_guard lock(mutex_);
    if (bus_ != nullptr) {
      return true;
    }
    bus_ = &bus;
    auto self = shared_from_this();
    state_subscription_ = bus.Subscribe(call::kCallStateTopic, [self](std::string_view payload) {
      std::lock_guard lock(self->mutex_);
      self->HandleStateEventLocked(payload);
    });
    phrase_subscription_ =
        bus.Subscribe(call::kTranscriptPhraseTopic, [self](std::string_view payload) {
          std::lock_guard lock(self->mutex_);
          self->HandlePhraseEventLocked(payload);
        });
    if (state_subscription_ == 0 || phrase_subscription_ == 0) {
      if (state_subscription_ != 0) {
        bus_->Unsubscribe(state_subscription_);
        state_subscription_ = 0;
      }
      if (phrase_subscription_ != 0) {
        bus_->Unsubscribe(phrase_subscription_);
        phrase_subscription_ = 0;
      }
      bus_ = nullptr;
      return false;
    }
    return true;
  }

  void Detach() {
    std::lock_guard lock(mutex_);
    if (bus_ == nullptr) {
      return;
    }
    if (state_subscription_ != 0) {
      bus_->Unsubscribe(state_subscription_);
      state_subscription_ = 0;
    }
    if (phrase_subscription_ != 0) {
      bus_->Unsubscribe(phrase_subscription_);
      phrase_subscription_ = 0;
    }
    bus_ = nullptr;
  }

  auto BeginCall(const MeetingStartInfo& start, std::string* error) -> bool {
    std::lock_guard lock(mutex_);
    return StartMeetingLocked(start.call_id, start.workspace_id, start.title, error) != nullptr;
  }

  auto AppendPhrase(const std::string& call_id, const document::MeetingTranscriptPhrase& phrase,
                    std::string* error) -> bool {
    std::lock_guard lock(mutex_);
    return AppendPhraseToMeetingLocked(call_id, phrase, error);
  }

  auto SetState(const std::string& call_id, document::MeetingLifecycleState state,
                const std::string& reason, std::string* error) -> bool {
    std::lock_guard lock(mutex_);
    const auto found = meetings_.find(call_id);
    if (found == meetings_.end()) {
      if (error != nullptr) {
        *error = "No meeting document is being recorded for call '" + call_id + "'.";
      }
      return false;
    }
    return TransitionLocked(found->second, state, reason, error);
  }

  auto SetSummary(const std::string& call_id, const QJsonObject& summary, std::string* error)
      -> bool {
    std::lock_guard lock(mutex_);
    const auto found = meetings_.find(call_id);
    if (found == meetings_.end()) {
      if (error != nullptr) {
        *error = "No meeting document is being recorded for call '" + call_id + "'.";
      }
      return false;
    }
    auto& meeting = found->second;
    if (meeting.document.state != document::MeetingLifecycleState::kCompleted) {
      if (error != nullptr) {
        *error = "A summary can only be attached to a completed meeting.";
      }
      return false;
    }
    std::string validation_error;
    if (!document::ValidateMeetingSummary(meeting.document, summary, &validation_error)) {
      if (error != nullptr) {
        *error = validation_error;
      }
      return false;
    }
    const auto previous_summary = meeting.document.summary;
    meeting.document.summary = summary;
    if (!SaveMeetingLocked(meeting, true, error)) {
      meeting.document.summary = previous_summary;
      return false;
    }
    return true;
  }

  [[nodiscard]] auto DocumentIdForCall(const std::string& call_id) const
      -> std::optional<std::string> {
    std::lock_guard lock(mutex_);
    const auto found = meetings_.find(call_id);
    if (found == meetings_.end()) {
      return std::nullopt;
    }
    return found->second.page_id;
  }

 private:
  auto ClockNow() const -> std::string {
    if (clock_) {
      auto value = clock_();
      if (!value.empty()) {
        return value;
      }
    }
    return NowUtc();
  }

  auto StartMeetingLocked(const std::string& call_id, const std::string& workspace_id,
                          const std::string& title, std::string* error) -> ActiveMeeting* {
    if (call_id.empty()) {
      if (error != nullptr) {
        *error = "A meeting record needs a non-empty call id.";
      }
      return nullptr;
    }
    const auto existing = meetings_.find(call_id);
    if (existing != meetings_.end()) {
      return &existing->second;
    }
    if (!repository_) {
      if (error != nullptr) {
        *error = "No document repository is configured for meeting recording.";
      }
      return nullptr;
    }

    const auto now = ClockNow();
    ActiveMeeting meeting;
    meeting.page_id = NewId();
    meeting.metadata.id = meeting.page_id;
    meeting.metadata.schema_version = document::SchemaVersion::kV1;
    meeting.metadata.kind = document::DocumentKind::kMeeting;
    meeting.metadata.title = title.empty() ? "Meeting " + now : title;
    meeting.metadata.workspace_id =
        workspace_id.empty() ? std::string(kDefaultWorkspace) : workspace_id;
    meeting.metadata.created_at = now;
    meeting.metadata.updated_at = now;
    meeting.metadata.created_by = author_id_;
    meeting.metadata.updated_by = author_id_;
    meeting.metadata.content_version = 1;
    meeting.document.title = meeting.metadata.title;
    meeting.document.call_id = call_id;
    meeting.document.state = document::MeetingLifecycleState::kRecording;
    meeting.document.started_at = now;

    if (!SaveMeetingLocked(meeting, false, error)) {
      return nullptr;
    }
    return &meetings_.emplace(call_id, std::move(meeting)).first->second;
  }

  auto AppendPhraseToMeetingLocked(const std::string& call_id,
                                   const document::MeetingTranscriptPhrase& phrase,
                                   std::string* error) -> bool {
    if (call_id.empty()) {
      if (error != nullptr) {
        *error = "A transcript phrase needs a non-empty call id.";
      }
      return false;
    }
    if (phrase.evidence_id.empty()) {
      if (error != nullptr) {
        *error = "A transcript phrase needs a non-empty evidence id.";
      }
      return false;
    }

    auto* meeting = StartMeetingLocked(call_id, {}, {}, error);
    if (meeting == nullptr) {
      return false;
    }
    if (meeting->finalized) {
      return true;
    }
    if (document::FindMeetingPhraseByEvidenceId(meeting->document, phrase.evidence_id) != nullptr) {
      return true;
    }

    auto previous_phrases = meeting->document.phrases;
    meeting->document.phrases.push_back(phrase);
    document::SortMeetingPhrases(&meeting->document.phrases);
    if (!SaveMeetingLocked(*meeting, true, error)) {
      meeting->document.phrases = std::move(previous_phrases);
      return false;
    }
    return true;
  }

  auto TransitionLocked(ActiveMeeting& meeting, document::MeetingLifecycleState state,
                        const std::string& reason, std::string* error) -> bool {
    if (state == document::MeetingLifecycleState::kRecording) {
      if (meeting.finalized) {
        if (error != nullptr) {
          *error = "A finished meeting cannot return to recording.";
        }
        return false;
      }
      meeting.document.state = state;
      meeting.document.ended_at.reset();
      meeting.document.error.reset();
      return SaveMeetingLocked(meeting, true, error);
    }

    if (meeting.finalized) {
      return true;
    }
    const auto previous_state = meeting.document.state;
    const auto previous_ended = meeting.document.ended_at;
    const auto previous_error = meeting.document.error;
    meeting.document.state = state;
    meeting.document.ended_at = ClockNow();
    if (state == document::MeetingLifecycleState::kFailed) {
      meeting.document.error = reason.empty() ? std::nullopt : std::optional<std::string>(reason);
    } else {
      meeting.document.error.reset();
    }
    meeting.finalized = true;
    if (!SaveMeetingLocked(meeting, true, error)) {
      meeting.document.state = previous_state;
      meeting.document.ended_at = previous_ended;
      meeting.document.error = previous_error;
      meeting.finalized = false;
      return false;
    }
    return true;
  }

  auto SaveMeetingLocked(ActiveMeeting& meeting, bool is_update, std::string* error) -> bool {
    if (!repository_) {
      if (error != nullptr) {
        *error = "No document repository is configured for meeting recording.";
      }
      return false;
    }
    const auto now = ClockNow();
    if (is_update) {
      meeting.metadata.updated_at = now;
      meeting.metadata.updated_by = author_id_;
      if (meeting.metadata.content_version < 1) {
        meeting.metadata.content_version = 1;
      } else {
        ++meeting.metadata.content_version;
      }
    }
    meeting.metadata.title = meeting.document.title;

    const auto snapshot = document::SerializeMeetingDocument(meeting.document);
    const auto validation = document::ValidateMeetingSnapshotJson(snapshot);
    if (validation.error) {
      if (error != nullptr) {
        *error = "Meeting snapshot is invalid: " + validation.error->message;
      }
      return false;
    }
    storage::DocumentRecord record;
    record.metadata = meeting.metadata;
    record.raw_snapshot_json = snapshot.toStdString();
    const auto saved = repository_->SaveDocument(record);
    if (saved.error) {
      if (error != nullptr) {
        *error = saved.error->message;
      }
      return false;
    }
    return SavePropertiesLocked(meeting, error);
  }

  auto EnsureDefinitionLocked(std::vector<knowledge::PropertyDefinition>& definitions,
                              const document::DocumentKindPropertySpec& spec,
                              const std::string& workspace_id, const std::string& now,
                              std::string* error) -> std::optional<knowledge::PropertyDefinition> {
    const auto found =
        std::find_if(definitions.begin(), definitions.end(), [&spec](const auto& definition) {
          return definition.state == knowledge::RecordState::kActive &&
                 definition.name == spec.name && definition.value_kind == spec.value_kind &&
                 definition.options == spec.options;
        });
    if (found != definitions.end()) {
      return *found;
    }

    knowledge::PropertyDefinition definition{
        .id = NewId(),
        .workspace_id = workspace_id,
        .name = spec.name,
        .value_kind = spec.value_kind,
        .options = spec.options,
        .audit = knowledge::AuditMetadata{.created_at = now,
                                          .updated_at = now,
                                          .created_by = author_id_,
                                          .updated_by = author_id_},
    };
    const auto saved = repository_->SavePropertyDefinition(definition);
    if (saved.error) {
      if (error != nullptr) {
        *error = saved.error->message;
      }
      return std::nullopt;
    }
    definitions.push_back(definition);
    return definition;
  }

  auto SavePropertiesLocked(ActiveMeeting& meeting, std::string* error) -> bool {
    const auto* descriptor =
        document::DocumentKindRegistry::Default().Find(document::DocumentKind::kMeeting);
    if (descriptor == nullptr) {
      if (error != nullptr) {
        *error = "The meeting document kind is not registered.";
      }
      return false;
    }
    const auto workspace_id = meeting.metadata.workspace_id;
    auto definitions_result = repository_->ListPropertyDefinitions(workspace_id);
    if (definitions_result.error) {
      if (error != nullptr) {
        *error = definitions_result.error->message;
      }
      return false;
    }
    auto values_result = repository_->ListPagePropertyValues(workspace_id, meeting.page_id);
    if (values_result.error) {
      if (error != nullptr) {
        *error = values_result.error->message;
      }
      return false;
    }
    std::map<std::string, knowledge::PagePropertyValue> existing_values;
    for (const auto& value : values_result.values) {
      existing_values.emplace(value.property_definition_id, value);
    }

    const auto now = meeting.metadata.updated_at.empty() ? ClockNow() : meeting.metadata.updated_at;
    const auto participant_names = document::MeetingParticipantNames(meeting.document);
    for (const auto& spec : descriptor->property_catalog) {
      std::optional<std::vector<std::string>> wanted;
      if (spec.name == document::kMeetingParticipantsProperty) {
        if (!participant_names.empty()) {
          wanted = participant_names;
        }
      } else if (spec.name == document::kMeetingStartTimeProperty) {
        if (!meeting.document.started_at.empty()) {
          wanted = std::vector<std::string>{meeting.document.started_at};
        }
      } else if (spec.name == document::kMeetingEndTimeProperty) {
        if (meeting.document.ended_at) {
          wanted = std::vector<std::string>{*meeting.document.ended_at};
        }
      } else if (spec.name == document::kMeetingStateProperty) {
        wanted = std::vector<std::string>{std::string(document::ToString(meeting.document.state))};
      } else if (spec.name == document::kMeetingSourceCallProperty) {
        if (!meeting.document.call_id.empty()) {
          wanted = std::vector<std::string>{meeting.document.call_id};
        }
      }
      auto definition =
          EnsureDefinitionLocked(definitions_result.definitions, spec, workspace_id, now, error);
      if (!definition) {
        return false;
      }
      if (!wanted || wanted->empty()) {
        continue;
      }

      const auto existing = existing_values.find(definition->id);
      if (existing != existing_values.end()) {
        if (SameValues(existing->second.values, *wanted)) {
          continue;
        }
        auto value = existing->second;
        value.values = *wanted;
        value.audit.updated_at = now;
        value.audit.updated_by = author_id_;
        const auto saved = repository_->SavePagePropertyValue(value);
        if (saved.error) {
          if (error != nullptr) {
            *error = saved.error->message;
          }
          return false;
        }
        continue;
      }

      knowledge::PagePropertyValue value{
          .id = NewId(),
          .workspace_id = workspace_id,
          .page_id = meeting.page_id,
          .property_definition_id = definition->id,
          .values = *wanted,
          .audit = knowledge::AuditMetadata{.created_at = now,
                                            .updated_at = now,
                                            .created_by = author_id_,
                                            .updated_by = author_id_},
      };
      const auto saved = repository_->SavePagePropertyValue(value);
      if (saved.error) {
        if (error != nullptr) {
          *error = saved.error->message;
        }
        return false;
      }
    }
    return true;
  }

  void HandleStateEventLocked(std::string_view payload) {
    const auto parsed =
        QJsonDocument::fromJson(QByteArray(payload.data(), static_cast<qsizetype>(payload.size())));
    if (!parsed.isObject()) {
      return;
    }
    const auto object = parsed.object();
    const auto call_id = ReadString(object.value(QStringLiteral("call_id")));
    const auto state = ReadString(object.value(QStringLiteral("state")));
    if (call_id.empty()) {
      return;
    }
    std::string error_text;
    if (state == "running") {
      if (!meetings_.contains(call_id)) {
        std::string error;
        if (StartMeetingLocked(call_id, ReadString(object.value(QStringLiteral("workspace_id"))),
                               ReadString(object.value(QStringLiteral("meeting_title"))),
                               &error) == nullptr) {
          spdlog::warn("Meeting recorder: could not create a meeting for call {}: {}", call_id,
                       error);
        }
      }
      return;
    }
    const auto found = meetings_.find(call_id);
    if (found == meetings_.end()) {
      return;
    }
    if (state == "failed") {
      error_text = ReadString(object.value(QStringLiteral("error")));
      std::string error;
      if (!TransitionLocked(found->second, document::MeetingLifecycleState::kFailed, error_text,
                            &error)) {
        spdlog::warn("Meeting recorder: could not mark meeting {} failed: {}", call_id, error);
      }
      return;
    }
    if (state == "idle" && !found->second.finalized) {
      std::string error;
      if (!TransitionLocked(found->second, document::MeetingLifecycleState::kCompleted, {},
                            &error)) {
        spdlog::warn("Meeting recorder: could not finalize meeting {}: {}", call_id, error);
      }
    }
  }

  void HandlePhraseEventLocked(std::string_view payload) {
    const auto parsed =
        QJsonDocument::fromJson(QByteArray(payload.data(), static_cast<qsizetype>(payload.size())));
    if (!parsed.isObject()) {
      return;
    }
    const auto object = parsed.object();
    const auto call_id = ReadString(object.value(QStringLiteral("call_id")));
    if (call_id.empty()) {
      return;
    }
    const std::string role_text = ReadString(object.value(QStringLiteral("role")));
    const auto role = document::MeetingTrackRoleFromString(role_text);
    if (!role) {
      return;
    }
    document::MeetingTranscriptPhrase phrase;
    phrase.evidence_id = ReadString(object.value(QStringLiteral("evidence_id")));
    phrase.track_id = ReadString(object.value(QStringLiteral("track_id")));
    phrase.role = *role;
    phrase.speaker_name = ReadString(object.value(QStringLiteral("speaker_name")));
    phrase.text = ReadString(object.value(QStringLiteral("text")));
    if (phrase.evidence_id.empty() || phrase.track_id.empty() || phrase.speaker_name.empty()) {
      return;
    }
    if (!ReadInt64(object.value(QStringLiteral("start_ms")), &phrase.start_ms) ||
        !ReadInt64(object.value(QStringLiteral("end_ms")), &phrase.end_ms) || phrase.start_ms < 0 ||
        phrase.end_ms < phrase.start_ms) {
      return;
    }

    auto found = meetings_.find(call_id);
    if (found == meetings_.end()) {
      std::string error;
      auto* meeting =
          StartMeetingLocked(call_id, ReadString(object.value(QStringLiteral("workspace_id"))),
                             ReadString(object.value(QStringLiteral("meeting_title"))), &error);
      if (meeting == nullptr) {
        spdlog::warn("Meeting recorder: could not create a meeting for call {}: {}", call_id,
                     error);
        return;
      }
      found = meetings_.find(call_id);
    }
    if (found->second.finalized) {
      return;
    }
    if (document::FindMeetingPhraseByEvidenceId(found->second.document, phrase.evidence_id) !=
        nullptr) {
      return;
    }
    found->second.document.phrases.push_back(std::move(phrase));
    document::SortMeetingPhrases(&found->second.document.phrases);
    std::string error;
    if (!SaveMeetingLocked(found->second, true, &error)) {
      spdlog::warn("Meeting recorder: could not persist a transcript phrase for call {}: {}",
                   call_id, error);
    }
  }

  std::shared_ptr<storage::LocalDocumentRepository> repository_;
  std::string author_id_;
  Clock clock_;
  mutable std::mutex mutex_;
  std::map<std::string, ActiveMeeting> meetings_;
  plugins::EventBus* bus_ = nullptr;
  std::uint64_t state_subscription_ = 0;
  std::uint64_t phrase_subscription_ = 0;
};

MeetingRecorder::MeetingRecorder(std::shared_ptr<storage::LocalDocumentRepository> repository,
                                 std::string author_id, Clock clock)
    : impl_(std::make_shared<Impl>(std::move(repository), std::move(author_id), std::move(clock))) {
}

MeetingRecorder::~MeetingRecorder() {
  if (impl_) {
    impl_->Detach();
  }
}

void MeetingRecorder::SetRepository(std::shared_ptr<storage::LocalDocumentRepository> repository) {
  impl_->SetRepository(std::move(repository));
}

auto MeetingRecorder::Attach(plugins::EventBus& bus) -> bool {
  return impl_->Attach(bus);
}

void MeetingRecorder::Detach() {
  impl_->Detach();
}

auto MeetingRecorder::BeginCall(const MeetingStartInfo& start, std::string* error) -> bool {
  return impl_->BeginCall(start, error);
}

auto MeetingRecorder::AppendPhrase(const std::string& call_id,
                                   const document::MeetingTranscriptPhrase& phrase,
                                   std::string* error) -> bool {
  return impl_->AppendPhrase(call_id, phrase, error);
}

auto MeetingRecorder::SetState(const std::string& call_id, document::MeetingLifecycleState state,
                               const std::string& reason, std::string* error) -> bool {
  return impl_->SetState(call_id, state, reason, error);
}

auto MeetingRecorder::SetSummary(const std::string& call_id, const QJsonObject& summary,
                                 std::string* error) -> bool {
  return impl_->SetSummary(call_id, summary, error);
}

auto MeetingRecorder::DocumentIdForCall(const std::string& call_id) const
    -> std::optional<std::string> {
  return impl_->DocumentIdForCall(call_id);
}

}  // namespace cppwiki::meeting
