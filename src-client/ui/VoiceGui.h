#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include <windows.h>

#include "net/Uuid.h"

namespace levi_voicechat::voice {
class VoiceSession;
}

namespace levi_voicechat::ui {

struct GuiConfig {
    int   toggleKey = 'G'; // virtual-key code that opens/closes the GUI, 0 = disabled
    int   muteKey   = 0;   // virtual-key code that toggles the microphone mute, 0 = disabled
    float scale     = 1.0f;
};

struct GuiCallbacks {
    std::function<void()>            settingsChanged; // persist the live settings (config.json)
    std::function<std::string()>     connect;         // returns an error message, empty on success
    std::function<void()>            disconnect;
    std::function<void(bool)>        openChanged;
};

// Simple Voice Chat style settings screen. Like the HUD it is a separate window (own thread), so it
// never touches the game's renderer. It is a small dark panel centred over the game window with two
// tabs: "Settings" (mic level, mute/deafen, activation, push-to-talk key, gain, volume, threshold,
// connect/disconnect) and "Players" (per-player volume and local mute).
class VoiceGui {
public:
    ~VoiceGui() { stop(); }

    void start(voice::VoiceSession* session, GuiConfig const& cfg, GuiCallbacks cb);
    void stop();
    void toggle(); // thread-safe
    bool isOpen() const { return mOpen.load(); }

private:
    enum class Tab { Settings, Players };
    enum Id : int {
        None = 0,
        TabSettings,
        TabPlayers,
        BtnClose,
        BtnMute,
        BtnDeafen,
        BtnActivation,
        BtnPttKey,
        BtnConnect,
        BtnNoise,
        SliderGain,
        SliderOutput,
        SliderThreshold,
        SliderNoise,
        SliderPlayer,
        BtnPlayerMute,
    };
    struct Hit {
        RECT r;
        int  id;
        int  arg;
    };

    static LRESULT CALLBACK wndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT                 handle(HWND, UINT, WPARAM, LPARAM);
    void                    threadMain();
    void                    tick();
    void                    open();
    void                    close(bool refocusGame);
    void                    paint(HDC dc, int w, int h);

    void onMouseDown(int x, int y);
    void onMouseUp();
    void onMouseMove(int x, int y);
    void onKeyDown(WPARAM vk, LPARAM lp);
    void applyDrag(int x);
    void changed();

    int u(int v) const { return static_cast<int>(static_cast<float>(v) * mScale + 0.5f); }

    voice::VoiceSession* mSession = nullptr;
    GuiConfig            mCfg;
    GuiCallbacks         mCb;
    std::thread          mThread;
    std::atomic<HWND>    mHwnd{nullptr};
    std::atomic<bool>    mRun{false};
    std::atomic<bool>    mOpen{false};

    // ---- GUI-thread state --------------------------------------------------------------------
    HWND              mGame = nullptr;
    float             mScale = 1.0f;
    Tab               mTab = Tab::Settings;
    std::vector<Hit>  mHits;           // rebuilt on every paint, topmost last
    std::vector<net::Uuid> mRows;      // players shown in the last paint (Hit::arg indexes this)
    POINT             mMouse{-1, -1};
    bool              mTrackingLeave = false;
    int               mScroll = 0;     // Players tab, physical pixels
    bool              mRebind = false; // waiting for a key for push-to-talk
    std::wstring      mMsg;
    bool              mPrevToggle = false;
    bool              mPrevMute   = false;

    int       mDragId = None;
    int       mDragArg = 0;
    RECT      mDragRect{};
    net::Uuid mDragPlayer;
};

} // namespace levi_voicechat::ui
