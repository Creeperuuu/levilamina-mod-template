#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <ll/api/event/Listener.h>
#include <ll/api/mod/NativeMod.h>

#include "Config.h"
#include "audio/Devices.h"
#include "player/PlayerApi.h"
#include "yt/YouTube.h"

class ClientInstance;
class MinecraftUIRenderContext;
namespace mce {
class Color;
}
namespace ll::event {
inline namespace input {
class KeyInputEvent;
class MouseInputEvent;
} // namespace input
inline namespace render {
class AfterUIRenderEvent;
} // namespace render
} // namespace ll::event

namespace levi_music::ui {

// The music player panel, drawn inside the game with Minecraft's own UI renderer (no extra window, no overlay).
//
// How it works (the same approach CameraOverhaul uses for its settings panel):
//  * ll::event::AfterUIRenderEvent gives us the MinecraftUIRenderContext every frame; the panel is drawn on top
//    of hud_screen with fillRectangle / drawRectangle / drawDebugText. It is an immediate-mode UI.
//  * While it is open, ll::event::KeyInputEvent / MouseInputEvent are cancelled so the game does not react to
//    keys or the mouse, the OS cursor is released (and ClientInstance::grabMouse is blocked) so it can be used.
//  * The mouse position / buttons are polled with the Win32 API; typed characters are translated from the key
//    codes with ToUnicodeEx (so spaces, upper case and the keyboard layout work).
class GameUi {
public:
    struct Host {
        Config*               cfg    = nullptr;
        player::PlayerApi*    player = nullptr;
        std::function<void()> saveConfig;
    };

    bool enable(std::shared_ptr<ll::mod::NativeMod> const& self, Host host);
    void disable();

    // Asks the panel to open (or close) as soon as the HUD is on screen.
    void requestOpen() noexcept;
    void requestClose(bool regrabMouse) noexcept;
    bool isOpen() const noexcept { return mActive.load(std::memory_order_relaxed); }

private:
    using Clock = std::chrono::steady_clock;

    struct R {
        float x = 0, y = 0, w = 0, h = 0;
    };

    // One key press handed from the input event to the render thread.
    struct KeyEv {
        int     vk       = 0;
        wchar_t ch       = 0; // 0 if the key does not type a character
        bool    ctrl     = false;
        bool    consumed = false;
    };

    enum Tab { TabPlayer = 0, TabQueue = 1, TabSearch = 2, TabAudio = 3, TabKeys = 4, TabLyrics = 5, TabCount = 6 };

    struct SliderResult {
        bool changed = false;
        bool ended   = false; // the mouse was released after dragging it
    };

    // ---- events -----------------------------------------------------------------------------
    void onKey(ll::event::KeyInputEvent& ev) noexcept;
    void onMouse(ll::event::MouseInputEvent& ev) noexcept;
    void onRender(ll::event::render::AfterUIRenderEvent& ev) noexcept;

    void openNow(ClientInstance& client) noexcept;
    void finishClose(ClientInstance* client, bool regrabMouse) noexcept;
    void keepCursorVisible(ClientInstance& client, Clock::time_point now) noexcept;
    void pollKeyRepeat(Clock::time_point now);

    // ---- frame ------------------------------------------------------------------------------
    void drawPanel();
    void drawPlayerTab();
    void drawQueueTab();
    void drawSearchTab();
    void drawAudioTab();
    void drawKeysTab();
    void drawLyricsTab();
    void drawTrackRow(R row, float textW, yt::TrackInfo const& t, std::string const& prefix);
    void runSearch();
    void refreshDevices();
    void saveConfig();

    // ---- immediate-mode widgets (all coordinates are in panel "design" units) -----------------
    void         fill(R r, ::mce::Color const& c, float alpha);
    void         outline(R r, ::mce::Color const& c, float alpha);
    void         text(float x, float y, float w, std::string s, ::mce::Color const& c, int align, float scale = 0.85f);
    void         label(float x, float y, float w, std::string s, ::mce::Color const& c, float scale = 0.85f);
    bool         hover(R const& r) const;
    bool         button(R r, std::string const& label, bool active = false, ::mce::Color const* bg = nullptr);
    bool         toggleBox(R r, std::string const& label, bool on);
    SliderResult slider(R r, float& v, float lo, float hi, float step);
    bool         textField(R r, std::string& value, std::string const& hint);
    std::string  fit(std::string const& s, float width, float scale) const;

    // ---- state shared with the event threads ----------------------------------------------------
    Host                   mHost;
    ll::event::ListenerPtr mKeyListener{};
    ll::event::ListenerPtr mMouseListener{};
    ll::event::ListenerPtr mRenderListener{};
    bool                   mGrabHookInstalled = false;

    std::atomic<bool>    mActive{false};
    std::atomic<bool>    mClosePending{false};
    std::atomic<bool>    mRegrabOnClose{false};
    std::atomic<bool>    mOpenKeyHeld{false};
    std::atomic<int64_t> mOpenRequestedAt{0};
    std::atomic<int64_t> mLastFrameAt{0}; // last frame the panel was drawn (heartbeat)
    std::atomic<int64_t> mHudSeenAt{0};   // last frame the in-world HUD was on screen
    std::atomic<int>     mWheel{0};

    std::mutex          mKeyMutex;
    std::vector<KeyEv>  mKeyQueue;
    int                 mHeldVk = 0; // key currently held down, for key repeat
    wchar_t             mHeldCh = 0;
    int64_t             mHeldDownAt   = 0;
    int64_t             mHeldRepeatAt = 0;

    // ---- render thread only ----------------------------------------------------------------------
    MinecraftUIRenderContext* mCtx = nullptr;
    float                     mOx = 0, mOy = 0;   // top-left of the clipping rectangle (screen units)
    float                     mPx = 0, mPy = 0;   // top-left of the panel (screen units)
    float                     mS  = 1.0f;         // design -> screen scale
    float                     mMx = -1000, mMy = -1000; // mouse in design units
    bool                      mDown = false, mPressed = false, mReleased = false, mPrevDown = true;
    int                       mWheelSteps = 0;
    std::vector<KeyEv>        mKeys; // this frame's key presses
    bool                      mCloseRequested = false;

    int  mId = 0, mDragId = 0, mFocusId = 0, mSubmittedId = 0;
    Tab  mTab = TabPlayer;
    int  mCapturingKey = 0; // 0 none, 1 open, 2 pause, 3 skip, 4 stop

    int  mQueueTop  = 0;
    int  mSearchTop = 0;
    bool mScrubbing = false;
    float mScrubValue = 0.0f;

    std::string mInputText;
    std::string mSearchText;

    std::vector<audio::OutputDevice> mOutputs;
    bool                             mDevicesLoaded = false;

    std::mutex                 mSearchMutex;
    std::vector<yt::TrackInfo> mResults;
    std::string                mSearchStatus;
    std::atomic<bool>          mSearching{false};
};

} // namespace levi_music::ui
