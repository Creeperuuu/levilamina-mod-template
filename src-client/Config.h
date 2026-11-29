#pragma once

#include <string>

namespace levi_voicechat {

struct Config {
    int version = 1;

    // ---- Voice server connection -------------------------------------------------------
    // Connection string ("svc:<base64>") produced by a bridge/extension or captured from the
    // server's voicechat:secret message. See README.
    std::string connection;
    // Host of the voice chat server. Used when the connection data does not contain one.
    std::string voiceHost;
    bool        autoConnect = false;

    // ---- Audio ---------------------------------------------------------------------------
    // Device IDs as printed in the log at startup. Empty = system default.
    std::string inputDevice;
    std::string outputDevice;
    float       micGain      = 1.0f; // linear, 0..4
    float       outputVolume = 1.0f; // linear, 0..2

    // ---- Activation ------------------------------------------------------------------------
    std::string activation       = "ptt"; // "ptt" or "voice"
    int         pttKey           = 86;    // virtual-key code, 86 = 'V'
    float       voiceThresholdDb = -45.0f;

    // ---- HUD overlay -------------------------------------------------------------------------
    bool        hudEnabled      = true;
    std::string hudPosition     = "bottom-left"; // top-left, top-right, bottom-left, bottom-right
    float       hudScale        = 1.0f;
    bool        hudShowSpeakers = true;

    // ---- Realtime mic test (temporary trigger until the GUI exists) ----------------------------
    bool micTestOnStart  = false;
    int  micTestSeconds  = 10;
    bool micTestLoopback = true;
};

} // namespace levi_voicechat
