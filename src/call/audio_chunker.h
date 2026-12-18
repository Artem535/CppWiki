#ifndef CPPWIKI_SRC_CALL_AUDIO_CHUNKER_H_
#define CPPWIKI_SRC_CALL_AUDIO_CHUNKER_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace cppwiki::call {

// Accumulates interleaved PCM samples and emits fixed-size frames as soon as enough samples have
// arrived. Framework-free so the call transport can be unit-tested without a running call.
class AudioChunker {
 public:
  AudioChunker(std::size_t samples_per_channel, int channels);

  [[nodiscard]] auto Push(const std::vector<int16_t>& samples) -> std::vector<std::vector<int16_t>>;

  // Discards any partial-frame remainder, so stale samples from one source never prepend another.
  void Reset();

 private:
  std::size_t frame_size_;
  std::deque<int16_t> buffer_;
};

}  // namespace cppwiki::call

#endif  // CPPWIKI_SRC_CALL_AUDIO_CHUNKER_H_
