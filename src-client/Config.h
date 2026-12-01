#pragma once

#include <string>

namespace levi_music {

struct Config {
    int version = 1;

    // ---- Playback -------------------------------------------------------------------------
    int   volume        = 100;  // 0..200 %
    bool  autoAdvance   = true; // start the next queued track when one ends
    int   bufferSeconds = 3;    // decoded audio kept ready ahead of the speakers (1..10)
    float playbackSpeed = 1.0f; // 0.5..2.0, pitch is preserved

    // Output device ID (see the Settings tab). Empty = system default.
    std::string outputDevice;

    // Optional: path to yt-dlp.exe. Only used if the built-in YouTube resolver fails. Empty = never use it.
    std::string ytdlpPath;

    // ---- Hotkeys (Windows virtual-key codes, 0 = disabled) --------------------------------------
    int openKey  = 119; // F8: open/close the music player window
    int pauseKey = 0;   // pause / resume
    int skipKey  = 0;   // next track
    int stopKey  = 0;   // stop

    void clamp();
};

inline void Config::clamp() {
    if (volume < 0) volume = 0;
    if (volume > 200) volume = 200;
    if (bufferSeconds < 1) bufferSeconds = 1;
    if (bufferSeconds > 10) bufferSeconds = 10;
    if (playbackSpeed < 0.5f) playbackSpeed = 0.5f;
    if (playbackSpeed > 2.0f) playbackSpeed = 2.0f;
}

} // namespace levi_music
