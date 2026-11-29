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

    bool        noiseSuppression = false; // high-pass filter + adaptive noise gate
    float       noiseStrength    = 0.6f;  // 0..1

    // ---- Activation ------------------------------------------------------------------------
    std::string activation       = "ptt"; // "ptt" or "voice"
    int         pttKey           = 86;    // virtual-key code, 86 = 'V'
    float       voiceThresholdDb = -45.0f;

    // ---- HUD overlay -------------------------------------------------------------------------
    bool        hudEnabled      = true;
    std::string hudPosition     = "bottom-left"; // top-left, top-right, bottom-left, bottom-right
    float       hudScale        = 1.0f;
    bool        hudShowSpeakers = true;

    // ---- GUI -----------------------------------------------------------------------------------------
    // Virtual-key codes (https://learn.microsoft.com/windows/win32/inputdev/virtual-key-codes).
    // 71 = 'G'. 0 disables the key. Note: the keys also fire while typing in the game's chat.
    int   guiKey   = 71;  // opens/closes the voice chat GUI
    int   muteKey  = 0;   // toggles the microphone mute (disabled by default)
    float guiScale = 1.0f;

    // ---- Realtime mic test (temporary trigger until the GUI exists) ----------------------------
    bool micTestOnStart  = false;
    int  micTestSeconds  = 10;
    bool micTestLoopback = true;
};

} // namespace levi_voicechat
