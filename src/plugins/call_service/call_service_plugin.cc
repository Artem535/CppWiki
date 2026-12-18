#include "plugins/call_service/call_service_plugin.h"

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <chrono>
#include <string>
#include <utility>

#include "call/call_events.h"
#include "call/call_types.h"
#include "plugins/api/services.h"
#include "plugins/host.h"

namespace cppwiki::plugins {
namespace {

constexpr std::string_view kCallServiceManifest = R"json({
  "id": "cppwiki.meeting.call",
  "name": "Meeting call service",
  "version": "0.1.0",
  "api_version": 1,
  "min_platform_version": "0.1.0",
  "kind": "service",
  "permissions": {
    "events": {
      "publish": ["meeting.transcript.phrase.v1", "meeting.call.state.v1"],
      "subscribe": ["meeting.call.command.v1"]
    }
  }
})json";

auto MakeEvidenceId(const std::string& call_id, const transcription::TranscribedPhrase& phrase)
    -> std::string {
  // The phase-1 owner of the id is the call service. Persisting and re-citing these ids is the
  // transcript-persistence task; the value is stable for one phrase of one call.
  return call_id + ":" + phrase.track_id + ":" + std::to_string(phrase.start_ms) + ":" +
         std::to_string(phrase.end_ms);
}

auto StateName(call::CallState state) -> std::string_view {
  return call::ToString(state);
}

}  // namespace

CallServicePlugin::CallServicePlugin(CallServicePluginDependencies dependencies)
    : dependencies_(std::move(dependencies)), stop_deadline_(dependencies_.default_stop_deadline) {}

CallServicePlugin::~CallServicePlugin() {
  Stop();
}

auto CallServicePlugin::Start(IPluginContext& context) -> bool {
  if (call_service_) {
    return true;
  }
  if (!dependencies_.capture || !dependencies_.transport || !dependencies_.engine_factory) {
    return false;
  }
  auto capture = dependencies_.capture();
  auto transport = dependencies_.transport();
  if (!capture || !transport) {
    return false;
  }

  context_ = &context;
  capture_ = std::move(capture);
  transport_ = std::move(transport);
  call_service_ =
      std::make_unique<call::CallService>(*capture_, *transport_, dependencies_.engine_factory);
  call_service_->SetPhraseHandler(
      [this](const std::string& call_id, const transcription::TranscribedPhrase& phrase) {
        PublishPhrase(call_id, phrase);
      });
  call_service_->SetStateHandler(
      [this](const std::string& call_id, call::CallState state, const std::string& reason) {
        PublishState(call_id, state, reason);
      });

  command_subscription_ = context_->Events().Subscribe(
      call::kCallCommandTopic, [this](std::string_view payload) { HandleCommand(payload); });
  if (command_subscription_ == 0) {
    context_->Log().Write(LogLevel::kWarn, "could not subscribe to call commands");
  }
  return true;
}

void CallServicePlugin::Stop() {
  if (context_ != nullptr && command_subscription_ != 0) {
    context_->Events().Unsubscribe(command_subscription_);
    command_subscription_ = 0;
  }
  if (call_service_) {
    call_service_->StopCall(stop_deadline_);
    call_service_.reset();
  }
  ClearCallMetadata();
  transport_.reset();
  capture_.reset();
  context_ = nullptr;
}

auto CallServicePlugin::StartCall(const call::CallConfig& config, std::string* error) -> bool {
  if (!call_service_) {
    if (error != nullptr) {
      *error = "The call service plugin is not started.";
    }
    if (context_ != nullptr) {
      PublishState(config.call_id, call::CallState::kFailed,
                   "The call service plugin is not started.");
    }
    return false;
  }
  if (call_service_->State() != call::CallState::kIdle) {
    if (error != nullptr) {
      *error = "A call is already active.";
    }
    return false;
  }
  SetCallMetadata(config.workspace_id, config.meeting_title);
  std::string service_error;
  const bool started = call_service_->StartCall(config, &service_error);
  if (!started) {
    if (error != nullptr) {
      *error = service_error;
    }
    std::string call_id = config.call_id;
    if (call_id.empty()) {
      call_id = call_service_->CallId();
    }
    PublishState(call_id, call::CallState::kFailed,
                 service_error.empty() ? "The call could not be started." : service_error);
    ClearCallMetadata();
    return false;
  }
  stop_deadline_ = config.stop_deadline;
  if (stop_deadline_ < std::chrono::milliseconds::zero()) {
    stop_deadline_ = std::chrono::milliseconds::zero();
  }
  return true;
}

void CallServicePlugin::StopCall(std::chrono::milliseconds deadline) {
  if (call_service_) {
    call_service_->StopCall(deadline);
  }
  ClearCallMetadata();
}

auto CallServicePlugin::State() const -> call::CallState {
  return call_service_ ? call_service_->State() : call::CallState::kIdle;
}

void CallServicePlugin::SetCallMetadata(const std::string& workspace_id,
                                        const std::string& meeting_title) {
  std::lock_guard lock(metadata_mutex_);
  workspace_id_ = workspace_id;
  meeting_title_ = meeting_title;
}

void CallServicePlugin::ClearCallMetadata() {
  std::lock_guard lock(metadata_mutex_);
  workspace_id_.clear();
  meeting_title_.clear();
}

auto CallServicePlugin::WorkspaceId() const -> std::string {
  std::lock_guard lock(metadata_mutex_);
  return workspace_id_;
}

auto CallServicePlugin::MeetingTitle() const -> std::string {
  std::lock_guard lock(metadata_mutex_);
  return meeting_title_;
}

void CallServicePlugin::HandleCommand(std::string_view payload) {
  const auto parsed =
      QJsonDocument::fromJson(QByteArray(payload.data(), static_cast<qsizetype>(payload.size())));
  if (!parsed.isObject()) {
    PublishState({}, call::CallState::kFailed, "The call command is not valid JSON.");
    return;
  }
  const auto object = parsed.object();
  const auto action = object.value(QStringLiteral("action")).toString();
  if (action == QStringLiteral("start")) {
    call::CallConfig config;
    config.url = object.value(QStringLiteral("url")).toString().toStdString();
    config.token = object.value(QStringLiteral("token")).toString().toStdString();
    config.input_device = object.value(QStringLiteral("input_device")).toString().toStdString();
    config.host_name = object.value(QStringLiteral("host_name")).toString().toStdString();
    config.workspace_id = object.value(QStringLiteral("workspace_id")).toString().toStdString();
    config.meeting_title = object.value(QStringLiteral("meeting_title")).toString().toStdString();
    config.call_id = object.value(QStringLiteral("call_id")).toString().toStdString();
    const auto sample_rate = object.value(QStringLiteral("sample_rate"));
    if (sample_rate.isDouble()) {
      config.format.sample_rate = sample_rate.toInt(48000);
    }
    const auto stop_deadline = object.value(QStringLiteral("stop_deadline_ms"));
    if (stop_deadline.isDouble()) {
      config.stop_deadline = std::chrono::milliseconds(stop_deadline.toInt(5000));
    }
    std::string error;
    (void)StartCall(config, &error);
    return;
  }
  if (action == QStringLiteral("stop")) {
    StopCall(stop_deadline_);
    return;
  }
  PublishState({}, call::CallState::kFailed, "Unknown call command action.");
}

void CallServicePlugin::PublishPhrase(const std::string& call_id,
                                      const transcription::TranscribedPhrase& phrase) {
  if (context_ == nullptr) {
    return;
  }
  QJsonObject object;
  object.insert(QStringLiteral("call_id"), QString::fromStdString(call_id));
  object.insert(QStringLiteral("track_id"), QString::fromStdString(phrase.track_id));
  object.insert(QStringLiteral("role"), phrase.role == transcription::TrackRole::Host
                                            ? QStringLiteral("host")
                                            : QStringLiteral("participant"));
  object.insert(QStringLiteral("speaker_name"), QString::fromStdString(phrase.speaker_name));
  object.insert(QStringLiteral("start_ms"), static_cast<qint64>(phrase.start_ms));
  object.insert(QStringLiteral("end_ms"), static_cast<qint64>(phrase.end_ms));
  object.insert(QStringLiteral("text"), QString::fromStdString(phrase.text));
  object.insert(QStringLiteral("evidence_id"),
                QString::fromStdString(MakeEvidenceId(call_id, phrase)));
  object.insert(QStringLiteral("workspace_id"), QString::fromStdString(WorkspaceId()));
  object.insert(QStringLiteral("meeting_title"), QString::fromStdString(MeetingTitle()));
  const auto json = QJsonDocument(object).toJson(QJsonDocument::Compact);
  (void)context_->Events().Publish(
      call::kTranscriptPhraseTopic,
      std::string_view(json.constData(), static_cast<std::size_t>(json.size())));
}

void CallServicePlugin::PublishState(const std::string& call_id, call::CallState state,
                                     const std::string& reason) {
  if (context_ == nullptr) {
    return;
  }
  const auto state_name = StateName(state);
  QJsonObject object;
  object.insert(QStringLiteral("call_id"), QString::fromStdString(call_id));
  object.insert(QStringLiteral("state"),
                QString::fromUtf8(state_name.data(), static_cast<qsizetype>(state_name.size())));
  object.insert(QStringLiteral("error"), QString::fromStdString(reason));
  object.insert(QStringLiteral("workspace_id"), QString::fromStdString(WorkspaceId()));
  object.insert(QStringLiteral("meeting_title"), QString::fromStdString(MeetingTitle()));
  const auto json = QJsonDocument(object).toJson(QJsonDocument::Compact);
  (void)context_->Events().Publish(
      call::kCallStateTopic,
      std::string_view(json.constData(), static_cast<std::size_t>(json.size())));
}

auto RegisterCallServicePlugin(PluginHost& host, CallServicePluginDependencies dependencies)
    -> std::string {
  return host.Register(kCallServiceManifest, PluginTier::kNative,
                       [dependencies = std::move(dependencies)]() mutable {
                         return std::make_unique<CallServicePlugin>(std::move(dependencies));
                       });
}

}  // namespace cppwiki::plugins
