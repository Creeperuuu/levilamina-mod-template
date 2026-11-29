#pragma once

#include <cstddef>
#include <cstdint>

namespace levi_voicechat::audio {

// Same shape as Simple Voice Chat: 48 kHz, mono, 16-bit PCM, 20 ms frames.
constexpr uint32_t SampleRate      = 48000;
constexpr size_t   FrameMs         = 20;
constexpr size_t   FrameSamples    = SampleRate * FrameMs / 1000; // 960
constexpr float    SilenceFloorDb  = -90.0f;

} // namespace levi_voicechat::audio
