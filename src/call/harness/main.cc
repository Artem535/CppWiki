#include <QByteArray>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "call/call_events.h"
#include "call/call_service_runtime.h"
#include "call/call_types.h"
#include "call/qt_audio_capture.h"
#include "meeting/meeting_recorder.h"
#include "plugins/call_service/call_service_plugin.h"
#include "plugins/executor.h"
#include "plugins/host.h"
#include "storage/file_document_repository.h"

namespace {

namespace call = cppwiki::call;
namespace meeting = cppwiki::meeting;
namespace plugins = cppwiki::plugins;
namespace storage = cppwiki::storage;

std::atomic<bool> g_interrupted{false};

void OnSignal(int) {
  g_interrupted.store(true);
}

void PrintUsage() {
  std::cout << "Usage:\n"
            << "  cppwiki-call --list-devices\n"
            << "  cppwiki-call --url URL --token TOKEN [--device ID] [--sample-rate HZ]\n"
            << "                [--host-name NAME] [--duration-ms N] [--stop-deadline-ms N]\n"
            << "                [--models-dir DIR] [--call-id ID] [--record-dir DIR]\n"
            << "                [--workspace-id ID] [--meeting-title TITLE] [--author NAME]\n";
}

auto FlagValue(int argc, char** argv, int& index) -> std::string {
  if (index + 1 >= argc) {
    return {};
  }
  return argv[++index];
}

auto JsonPayload(const QJsonObject& object) -> std::string {
  const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
  return {bytes.constData(), static_cast<std::size_t>(bytes.size())};
}

struct SessionState {
  std::mutex mutex;
  std::condition_variable cv;
  std::string state = "idle";
  std::string error;
  std::string call_id;
};

}  // namespace

int main(int argc, char** argv) {
  QCoreApplication application(argc, argv);
  std::signal(SIGINT, OnSignal);
  std::signal(SIGTERM, OnSignal);

  bool list_devices = false;
  std::string url;
  std::string token;
  std::string device;
  std::string host_name;
  std::string models_dir;
  std::string call_id;
  std::string record_dir;
  std::string workspace_id = "default";
  std::string meeting_title;
  std::string author = "cppwiki-call";
  int sample_rate = 48000;
  std::chrono::milliseconds duration{0};
  std::chrono::milliseconds stop_deadline{5000};

  for (int index = 1; index < argc; ++index) {
    const std::string argument = argv[index];
    if (argument == "--list-devices") {
      list_devices = true;
    } else if (argument == "--url") {
      url = FlagValue(argc, argv, index);
    } else if (argument == "--token") {
      token = FlagValue(argc, argv, index);
    } else if (argument == "--device") {
      device = FlagValue(argc, argv, index);
    } else if (argument == "--host-name") {
      host_name = FlagValue(argc, argv, index);
    } else if (argument == "--models-dir") {
      models_dir = FlagValue(argc, argv, index);
    } else if (argument == "--call-id") {
      call_id = FlagValue(argc, argv, index);
    } else if (argument == "--record-dir") {
      record_dir = FlagValue(argc, argv, index);
    } else if (argument == "--workspace-id") {
      workspace_id = FlagValue(argc, argv, index);
    } else if (argument == "--meeting-title") {
      meeting_title = FlagValue(argc, argv, index);
    } else if (argument == "--author") {
      author = FlagValue(argc, argv, index);
    } else if (argument == "--sample-rate") {
      sample_rate = std::atoi(FlagValue(argc, argv, index).c_str());
    } else if (argument == "--duration-ms") {
      duration = std::chrono::milliseconds(std::atoi(FlagValue(argc, argv, index).c_str()));
    } else if (argument == "--stop-deadline-ms") {
      stop_deadline = std::chrono::milliseconds(std::atoi(FlagValue(argc, argv, index).c_str()));
    } else if (argument == "--help" || argument == "-h") {
      PrintUsage();
      return 0;
    } else {
      std::cerr << "Unknown argument: " << argument << '\n';
      PrintUsage();
      return 2;
    }
  }

  if (list_devices) {
    call::QtAudioCapture capture;
    const auto devices = capture.ListInputDevices();
    if (devices.empty()) {
      std::cout << "No audio input devices were found.\n";
      return 1;
    }
    for (const auto& info : devices) {
      std::cout << (info.is_default ? "* " : "  ") << info.id << "  " << info.name << '\n';
    }
    return 0;
  }

  if (url.empty() || token.empty()) {
    std::cerr << "--url and --token are required (or use --list-devices).\n";
    PrintUsage();
    return 2;
  }
  if (sample_rate <= 0) {
    std::cerr << "--sample-rate must be positive.\n";
    return 2;
  }
  if (duration < std::chrono::milliseconds::zero()) {
    std::cerr << "--duration-ms must not be negative.\n";
    return 2;
  }
  if (!models_dir.empty()) {
    qputenv("CPPWIKI_MODELS_DIR", QByteArray::fromStdString(models_dir));
  }

  plugins::ThreadExecutor executor;
  plugins::PluginHost host(executor, plugins::PlatformServices{});
  call::CallServiceRuntimeOptions options;
  options.app_dir = std::filesystem::path(QCoreApplication::applicationDirPath().toStdString());
  options.default_stop_deadline = stop_deadline;
  const auto registration_error =
      plugins::RegisterCallServicePlugin(host, call::MakeCallServicePluginDependencies(options));
  if (!registration_error.empty()) {
    std::cerr << "Could not register the call service plugin: " << registration_error << '\n';
    return 1;
  }

  host.StartAll();
  if (host.State("cppwiki.meeting.call") != plugins::PluginState::kStarted) {
    std::cerr << "Call service plugin did not start: " << host.Error("cppwiki.meeting.call")
              << '\n';
    executor.Stop();
    return 1;
  }

  std::unique_ptr<meeting::MeetingRecorder> recorder;
  if (!record_dir.empty()) {
    auto repository =
        std::make_shared<storage::FileDocumentRepository>(storage::FileDocumentRepositoryOptions{
            .storage_directory = std::filesystem::path(record_dir)});
    recorder = std::make_unique<meeting::MeetingRecorder>(std::move(repository), author);
  }

  SessionState session;
  std::mutex print_mutex;
  const auto state_subscription =
      host.Bus().Subscribe(call::kCallStateTopic, [&](std::string_view payload) {
        const auto parsed = QJsonDocument::fromJson(
            QByteArray(payload.data(), static_cast<qsizetype>(payload.size())));
        if (!parsed.isObject()) {
          return;
        }
        const auto object = parsed.object();
        const auto state = object.value(QStringLiteral("state")).toString().toStdString();
        const auto error = object.value(QStringLiteral("error")).toString().toStdString();
        const auto event_call_id = object.value(QStringLiteral("call_id")).toString().toStdString();
        {
          std::lock_guard lock(session.mutex);
          session.state = state;
          session.error = error;
          if (!event_call_id.empty()) {
            session.call_id = event_call_id;
          }
        }
        session.cv.notify_all();
      });
  const auto phrase_subscription =
      host.Bus().Subscribe(call::kTranscriptPhraseTopic, [&](std::string_view payload) {
        const auto parsed = QJsonDocument::fromJson(
            QByteArray(payload.data(), static_cast<qsizetype>(payload.size())));
        if (!parsed.isObject()) {
          return;
        }
        const auto object = parsed.object();
        std::lock_guard lock(print_mutex);
        std::cout << '[' << object.value(QStringLiteral("role")).toString().toStdString() << "] "
                  << object.value(QStringLiteral("speaker_name")).toString().toStdString() << " "
                  << object.value(QStringLiteral("start_ms")).toInteger() << '-'
                  << object.value(QStringLiteral("end_ms")).toInteger()
                  << " ms: " << object.value(QStringLiteral("text")).toString().toStdString()
                  << '\n';
        std::cout.flush();
      });

  if (recorder != nullptr && !recorder->Attach(host.Bus())) {
    std::cerr << "Could not attach the meeting recorder to the event bus.\n";
    host.Bus().Unsubscribe(state_subscription);
    host.Bus().Unsubscribe(phrase_subscription);
    host.StopAll();
    executor.Stop();
    return 1;
  }

  QJsonObject start_command;
  start_command.insert(QStringLiteral("action"), QStringLiteral("start"));
  start_command.insert(QStringLiteral("url"), QString::fromStdString(url));
  start_command.insert(QStringLiteral("token"), QString::fromStdString(token));
  start_command.insert(QStringLiteral("input_device"), QString::fromStdString(device));
  start_command.insert(QStringLiteral("sample_rate"), sample_rate);
  start_command.insert(QStringLiteral("host_name"), QString::fromStdString(host_name));
  start_command.insert(QStringLiteral("call_id"), QString::fromStdString(call_id));
  start_command.insert(QStringLiteral("workspace_id"), QString::fromStdString(workspace_id));
  start_command.insert(QStringLiteral("meeting_title"), QString::fromStdString(meeting_title));
  start_command.insert(QStringLiteral("stop_deadline_ms"),
                       static_cast<qint64>(stop_deadline.count()));
  if (host.Bus().Publish(call::kCallCommandTopic, JsonPayload(start_command)) == 0) {
    std::cerr << "No call service command subscriber accepted the start command.\n";
    host.Bus().Unsubscribe(state_subscription);
    host.Bus().Unsubscribe(phrase_subscription);
    host.StopAll();
    executor.Stop();
    return 1;
  }

  bool started = false;
  bool failed = false;
  std::string failure;
  {
    std::unique_lock lock(session.mutex);
    session.cv.wait_for(lock, std::chrono::seconds(60),
                        [&] { return session.state == "running" || session.state == "failed"; });
    started = session.state == "running";
    failed = session.state == "failed";
    failure = session.error;
  }
  if (!started) {
    std::cerr << "The call did not start";
    if (!failure.empty()) {
      std::cerr << ": " << failure;
    }
    std::cerr << '\n';
    host.Bus().Unsubscribe(state_subscription);
    host.Bus().Unsubscribe(phrase_subscription);
    host.StopAll();
    executor.Stop();
    return 1;
  }

  std::cout << "Call started. Press Ctrl+C or wait for --duration-ms." << '\n';
  {
    const auto deadline = std::chrono::steady_clock::now() + duration;
    std::unique_lock lock(session.mutex);
    while (!g_interrupted.load() && session.state == "running") {
      if (duration > std::chrono::milliseconds::zero() &&
          std::chrono::steady_clock::now() >= deadline) {
        break;
      }
      session.cv.wait_for(lock, std::chrono::milliseconds(100));
    }
    failed = session.state == "failed";
    failure = session.error;
  }
  if (failed) {
    std::cerr << "The call failed: " << failure << '\n';
  }

  QJsonObject stop_command;
  stop_command.insert(QStringLiteral("action"), QStringLiteral("stop"));
  (void)host.Bus().Publish(call::kCallCommandTopic, JsonPayload(stop_command));
  bool stopped = false;
  {
    std::unique_lock lock(session.mutex);
    session.cv.wait_for(lock, std::chrono::seconds(30), [&] { return session.state == "idle"; });
    stopped = session.state == "idle";
  }
  if (!stopped) {
    std::cerr << "The call did not report idle after stop.\n";
  }
  if (recorder != nullptr) {
    std::lock_guard lock(session.mutex);
    if (const auto document_id = recorder->DocumentIdForCall(session.call_id)) {
      std::cout << "Meeting document: " << *document_id << '\n';
    }
    recorder->Detach();
  }

  host.Bus().Unsubscribe(state_subscription);
  host.Bus().Unsubscribe(phrase_subscription);
  host.StopAll();
  executor.Stop();
  return failed || !stopped ? 1 : 0;
}
