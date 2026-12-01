#pragma once

#include <cstddef>
#include <cstdint>

namespace levi_music::audio {

// Everything inside the player runs at 48 kHz stereo; the output device converts if needed.
constexpr uint32_t SampleRate = 48000;
constexpr uint32_t Channels   = 2;

} // namespace levi_music::audio
