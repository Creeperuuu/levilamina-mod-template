#pragma once

#include <string>

namespace levi_voicechat {

struct Config {
    int version = 1;

    // Realtime mic test (temporary trigger until the GUI exists).
    bool micTestOnStart  = false;
    int  micTestSeconds  = 10;
    bool micTestLoopback = true;

    float micGain = 1.0f; // linear, 0..4

    // Device IDs as printed in the log at startup. Empty = system default.
    std::string inputDevice;
    std::string outputDevice;
};

} // namespace levi_voicechat
