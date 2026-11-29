#pragma once

#include <atomic>

namespace levi_voicechat::voice {

enum class Activation : int { PushToTalk = 0, Voice = 1 };

// Live settings shared between the GUI/config and the audio threads.
struct VoiceSettings {
    std::atomic<int>   activation{static_cast<int>(Activation::PushToTalk)};
    std::atomic<int>   pttKey{0x56};            // virtual-key code, default 'V'
    std::atomic<float> voiceThresholdDb{-45.0f}; // voice activation threshold
    std::atomic<float> micGain{1.0f};            // linear 0..4
    std::atomic<float> outputVolume{1.0f};       // linear 0..2
    std::atomic<bool>  noiseSuppression{false};  // high-pass + adaptive noise gate on the microphone
    std::atomic<float> noiseStrength{0.6f};      // 0..1, maximum attenuation of the gate
    std::atomic<bool>  micMuted{false};
    std::atomic<bool>  deafened{false};
};

} // namespace levi_voicechat::voice
