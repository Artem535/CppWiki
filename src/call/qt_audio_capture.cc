#include "call/qt_audio_capture.h"

#include <QAudio>
#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSource>
#include <QByteArray>
#include <QIODevice>
#include <QMediaDevices>
#include <QMetaObject>
#include <QObject>
#include <QThread>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cppwiki::call {
namespace {

auto ErrorText(QAudio::Error error) -> std::string {
  switch (error) {
    case QAudio::OpenError:
      return "The audio input device could not be opened.";
    case QAudio::IOError:
      return "The audio input device reported an input/output error.";
    case QAudio::UnderrunError:
      return "The audio input device could not keep up with capture.";
    case QAudio::FatalError:
      return "The audio input device failed.";
    case QAudio::NoError:
      return "The audio input device stopped.";
  }
  return "The audio input device failed.";
}

auto ResolveDevice(std::string_view device_id) -> std::optional<QAudioDevice> {
  if (device_id.empty()) {
    const auto default_device = QMediaDevices::defaultAudioInput();
    if (!default_device.isNull()) {
      return default_device;
    }
    const auto inputs = QMediaDevices::audioInputs();
    if (!inputs.isEmpty()) {
      return inputs.first();
    }
    return std::nullopt;
  }
  const auto wanted = QByteArray::fromStdString(std::string(device_id));
  for (const auto& candidate : QMediaDevices::audioInputs()) {
    if (candidate.id() == wanted) {
      return candidate;
    }
  }
  return std::nullopt;
}

class CaptureWorker final : public QObject {
 public:
  using AudioHandler = IAudioCapture::AudioHandler;
  using ErrorHandler = IAudioCapture::ErrorHandler;

  CaptureWorker() = default;
  ~CaptureWorker() override {
    Stop();
  }

  void SetAudioHandler(AudioHandler handler) {
    std::lock_guard lock(handler_mutex_);
    audio_handler_ = std::move(handler);
  }

  void SetErrorHandler(ErrorHandler handler) {
    std::lock_guard lock(handler_mutex_);
    error_handler_ = std::move(handler);
  }

  auto Start(std::string_view device_id, AudioFormat format, std::string* error) -> bool {
    Stop();
    const auto device = ResolveDevice(device_id);
    if (!device) {
      if (error != nullptr) {
        *error = device_id.empty() ? "No audio input device was found."
                                   : "The selected audio input device was not found.";
      }
      return false;
    }

    QAudioFormat audio_format;
    audio_format.setSampleRate(format.sample_rate);
    audio_format.setChannelCount(format.channels);
    audio_format.setChannelConfig(
        QAudioFormat::defaultChannelConfigForChannelCount(format.channels));
    audio_format.setSampleFormat(QAudioFormat::Int16);
    if (!device->isFormatSupported(audio_format)) {
      if (error != nullptr) {
        *error = "The audio input device does not support " + std::to_string(format.sample_rate) +
                 " Hz mono 16-bit audio.";
      }
      return false;
    }

    sample_rate_ = format.sample_rate;
    source_ = new QAudioSource(*device, audio_format, this);
    io_ = source_->start();
    if (io_ == nullptr) {
      if (error != nullptr) {
        *error = ErrorText(source_->error());
      }
      delete source_;
      source_ = nullptr;
      return false;
    }

    capturing_ = true;
    ++generation_;
    const auto generation = generation_;
    QObject::connect(io_, &QIODevice::readyRead, this, [this, generation] {
      if (generation == generation_) {
        OnReadyRead();
      }
    });
    QObject::connect(source_, &QAudioSource::stateChanged, this,
                     [this, generation](QAudio::State state) {
                       if (generation == generation_) {
                         OnStateChanged(state);
                       }
                     });
    return true;
  }

  void Stop() {
    ++generation_;
    const bool was_capturing = capturing_;
    capturing_ = false;
    if (io_ != nullptr) {
      QObject::disconnect(io_, nullptr, this, nullptr);
      io_ = nullptr;
    }
    if (source_ != nullptr) {
      QObject::disconnect(source_, nullptr, this, nullptr);
      source_->stop();
      delete source_;
      source_ = nullptr;
    }
    if (was_capturing) {
      // Nothing else to release; the device handle is owned by source_.
    }
  }

 private:
  void OnReadyRead() {
    if (!capturing_ || io_ == nullptr) {
      return;
    }
    const QByteArray bytes = io_->readAll();
    const auto sample_count = static_cast<std::size_t>(bytes.size()) / sizeof(int16_t);
    if (sample_count == 0) {
      return;
    }
    std::vector<int16_t> samples(sample_count);
    std::memcpy(samples.data(), bytes.constData(), sample_count * sizeof(int16_t));

    AudioHandler handler;
    {
      std::lock_guard lock(handler_mutex_);
      handler = audio_handler_;
    }
    if (!handler) {
      return;
    }
    try {
      handler(samples.data(), samples.size(), sample_rate_);
    } catch (...) {
    }
  }

  void OnStateChanged(QAudio::State state) {
    if (!capturing_ || state != QAudio::StoppedState) {
      return;
    }
    capturing_ = false;
    ErrorHandler handler;
    {
      std::lock_guard lock(handler_mutex_);
      handler = error_handler_;
    }
    if (handler) {
      const auto error = source_ != nullptr ? source_->error() : QAudio::NoError;
      try {
        handler(ErrorText(error));
      } catch (...) {
      }
    }
  }

  std::mutex handler_mutex_;
  AudioHandler audio_handler_;
  ErrorHandler error_handler_;
  QAudioSource* source_ = nullptr;
  QIODevice* io_ = nullptr;
  bool capturing_ = false;
  int sample_rate_ = 48000;
  std::uint64_t generation_ = 0;
};

class CaptureThread final : public QThread {
 public:
  CaptureThread() = default;
  ~CaptureThread() override {
    quit();
    wait();
  }

  [[nodiscard]] auto Worker() -> CaptureWorker* {
    std::unique_lock lock(mutex_);
    ready_cv_.wait(lock, [this] { return worker_ != nullptr || isFinished(); });
    return worker_;
  }

 protected:
  void run() override {
    auto worker = std::make_unique<CaptureWorker>();
    {
      std::lock_guard lock(mutex_);
      worker_ = worker.get();
    }
    ready_cv_.notify_all();
    exec();
    {
      std::lock_guard lock(mutex_);
      worker_ = nullptr;
    }
    // `worker` is destroyed here, on the thread whose event loop just ended.
  }

 private:
  std::mutex mutex_;
  std::condition_variable ready_cv_;
  CaptureWorker* worker_ = nullptr;
};

template <typename Fn>
void OnWorker(CaptureThread& thread, Fn&& fn) {
  auto* worker = thread.Worker();
  if (worker == nullptr) {
    return;
  }
  if (QThread::currentThread() == worker->thread()) {
    fn(worker);
    return;
  }
  QMetaObject::invokeMethod(
      worker,
      [worker, fn = std::forward<Fn>(fn)]() mutable {
        (void)worker;
        fn(worker);
      },
      Qt::BlockingQueuedConnection);
}

}  // namespace

class QtAudioCapture::Impl {
 public:
  Impl() {
    thread_.start();
    static_cast<void>(thread_.Worker());
  }

  CaptureThread thread_;
};

QtAudioCapture::QtAudioCapture() : impl_(std::make_unique<Impl>()) {}

QtAudioCapture::~QtAudioCapture() {
  Stop();
}

auto QtAudioCapture::ListInputDevices() const -> std::vector<AudioDeviceInfo> {
  auto devices = std::vector<AudioDeviceInfo>{};
  const auto default_id = QMediaDevices::defaultAudioInput().id();
  for (const auto& device : QMediaDevices::audioInputs()) {
    AudioDeviceInfo info;
    info.id = device.id().toStdString();
    info.name = device.description().toStdString();
    info.is_default = !default_id.isEmpty() && device.id() == default_id;
    devices.push_back(std::move(info));
  }
  return devices;
}

void QtAudioCapture::SetAudioHandler(AudioHandler handler) {
  OnWorker(impl_->thread_, [handler = std::move(handler)](CaptureWorker* worker) mutable {
    worker->SetAudioHandler(std::move(handler));
  });
}

void QtAudioCapture::SetErrorHandler(ErrorHandler handler) {
  OnWorker(impl_->thread_, [handler = std::move(handler)](CaptureWorker* worker) mutable {
    worker->SetErrorHandler(std::move(handler));
  });
}

auto QtAudioCapture::Start(std::string_view device_id, AudioFormat format, std::string* error)
    -> bool {
  bool started = false;
  std::string local_error;
  OnWorker(impl_->thread_, [&](CaptureWorker* worker) {
    started = worker->Start(device_id, format, &local_error);
  });
  if (!started && error != nullptr) {
    *error = local_error;
  }
  return started;
}

void QtAudioCapture::Stop() {
  OnWorker(impl_->thread_, [](CaptureWorker* worker) { worker->Stop(); });
}

}  // namespace cppwiki::call
