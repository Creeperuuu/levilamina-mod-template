#pragma once

#include <atomic>
#include <string>
#include <thread>

#include <windows.h>

namespace levi_voicechat::voice {
class VoiceSession;
}

namespace levi_voicechat::ui {

struct HudConfig {
    bool        enabled      = true;
    std::string position     = "bottom-left"; // top-left, top-right, bottom-left, bottom-right
    float       scale        = 1.0f;
    bool        showSpeakers = true;
};

// Click-through, always-on-top overlay that follows the game window and draws the voice chat
// HUD: microphone state, deafen, connection warning and a list of players currently speaking.
// It lives in its own window/thread, so it never touches the game's renderer.
class HudOverlay {
public:
    ~HudOverlay() { stop(); }

    void start(voice::VoiceSession* session, HudConfig const& cfg);
    void stop();
    void setConfig(HudConfig const& cfg);
    // While true the HUD no longer re-asserts its topmost position (used while the GUI is open).
    void setYield(bool yield) { mYield = yield; }

private:
    static LRESULT CALLBACK wndProc(HWND, UINT, WPARAM, LPARAM);
    void                    threadMain();
    void                    tick();
    void                    paint(HDC dc, int w, int h);
    HWND                    findGameWindow() const;

    voice::VoiceSession* mSession = nullptr;
    HudConfig            mCfg;
    std::thread          mThread;
    std::atomic<HWND>    mHwnd{nullptr};
    std::atomic<bool>    mRun{false};
    std::atomic<bool>    mYield{false};
    HWND                 mGame = nullptr;
};

} // namespace levi_voicechat::ui
