#ifndef CPPWIKI_SRC_CALL_AUDIO_UTILS_H_
#define CPPWIKI_SRC_CALL_AUDIO_UTILS_H_

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cppwiki::call {

// Averages interleaved frames into mono. A trailing partial frame is ignored.
inline void DownmixToMono(const int16_t* interleaved, std::size_t frames, int channels,
                          std::vector<int16_t>& out) {
  out.clear();
  if (channels <= 0) {
    return;
  }
  if (channels == 1) {
    out.assign(interleaved, interleaved + frames);
    return;
  }
  const auto channel_count = static_cast<std::size_t>(channels);
  out.resize(frames);
  for (std::size_t i = 0; i < frames; ++i) {
    int sum = 0;
    for (std::size_t channel = 0; channel < channel_count; ++channel) {
      sum += interleaved[i * channel_count + channel];
    }
    out[i] = static_cast<int16_t>(sum / channels);
  }
}

}  // namespace cppwiki::call

#endif  // CPPWIKI_SRC_CALL_AUDIO_UTILS_H_
