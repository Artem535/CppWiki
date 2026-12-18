#include "call/audio_chunker.h"

namespace cppwiki::call {

AudioChunker::AudioChunker(std::size_t samples_per_channel, int channels)
    : frame_size_(samples_per_channel * static_cast<std::size_t>(channels > 0 ? channels : 0)) {}

auto AudioChunker::Push(const std::vector<int16_t>& samples) -> std::vector<std::vector<int16_t>> {
  buffer_.insert(buffer_.end(), samples.begin(), samples.end());

  auto frames = std::vector<std::vector<int16_t>>{};
  if (frame_size_ == 0) {
    buffer_.clear();
    return frames;
  }
  while (buffer_.size() >= frame_size_) {
    frames.emplace_back(buffer_.begin(),
                        buffer_.begin() + static_cast<std::ptrdiff_t>(frame_size_));
    buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<std::ptrdiff_t>(frame_size_));
  }
  return frames;
}

void AudioChunker::Reset() {
  buffer_.clear();
}

}  // namespace cppwiki::call
