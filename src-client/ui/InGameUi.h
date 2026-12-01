#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include <ll/api/event/Listener.h>
#include <ll/api/mod/NativeMod.h>

#include <mc/deps/core/math/Color.h>

class ClientInstance;
class MinecraftUIRenderContext;
namespace ll::event {
inline namespace input {
class KeyInputEvent;
class MouseInputEvent;
} // namespace input
inline namespace render {
class AfterUIRenderEvent;
class BeforeUIRenderEvent;
} // namespace render
} // namespace ll::event

#include "audio/WasapiCommon.h"
#include "yt/YouTube.h"

namespace levi_music {
class MusicMod;
}

namespace levi_music::ui {

inline const ::mce::Color kAccentDefault(0.22f, 0.56f, 0.90f, 1.0f);

// In-game music player UI, drawn directly on Minecraft's own HUD layer via
// AfterUIRenderEvent / MinecraftUIRenderContext (the CameraOverhaul approach): while the panel
// is open the game's mouse is released and game input is cancelled, the panel renders only on
// hud_screen, and the configured hotkey (F8) toggles it. No separate window exists.
//
// Text fields are caret-based editors: left-aligned text, spaces and every keyboard layout
// accepted (characters are composed with ToUnicodeEx), arrows/backspace/delete/home/end work
// and Ctrl+V pastes from the clipboard (spaces kept).
class InGameUi {
public:
    using Clock = std::chrono::steady_clock;

    ~InGameUi() { stop(); }

    void start(MusicMod* mod);
    void stop();
    void toggle() noexcept;

    // Called by the flushText hook (a free function) right before the game consumes the queued
    // UI text; see the comment at mFlushArm below.
    void flushDraw(MinecraftUIRenderContext& ctx) noexcept;

private:
    struct Field {
        std::string value;
        size_t      caret = 0; // byte index into value, always on a UTF-8 boundary
    };
    struct Rect {
        float x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f;
        float w() const noexcept { return x1 - x0; }
        float h() const noexcept { return y1 - y0; }
        bool  contains(float x, float y) const noexcept { return x >= x0 && x <= x1 && y >= y0 && y <= y1; }
    };
    struct UiFrame {
        MinecraftUIRenderContext& ctx;
        float                     ox, oy;
        float                     mx, my;
        bool                      left = false, pressed = false, released = false;
        bool                      shift = false;
    };

    enum Tab { TabNow = 0, TabQueue = 1, TabSearch = 2, TabSettings = 3 };

    void onKey(ll::event::KeyInputEvent& ev) noexcept;
    void onMouse(ll::event::MouseInputEvent& ev) noexcept;
    void onRender(ll::event::render::AfterUIRenderEvent& ev) noexcept;

    void openNow(ClientInstance& client) noexcept;
    void finishClose(ClientInstance* client, bool regrabMouse) noexcept;
    void keepCursorVisible(ClientInstance& client, Clock::time_point now) noexcept;

    // render-thread UI
    void drawPanel(MinecraftUIRenderContext& ctx, float ox, float oy, float sw, float sh);
    void drawNowTab(UiFrame& f, Rect const& area);
    void drawQueueTab(UiFrame& f, Rect const& area);
    void drawSearchTab(UiFrame& f, Rect const& area);
    void drawSettingsTab(UiFrame& f, Rect const& area);
    bool button(UiFrame& f, Rect const& r, std::string const& text, bool active = false, ::mce::Color const& accent = kAccentDefault);
    bool toggleRow(UiFrame& f, Rect const& r, std::string const& text, bool on);
    bool slider(UiFrame& f, Rect const& r, int id, float& v, float lo, float hi);
    void textField(UiFrame& f, Rect const& r, Field& fld, int id, std::string const& hint);
    void drawTrackRow(UiFrame& f, Rect const& row, yt::TrackInfo const& t, std::string const& prefix);
    void consumeFrameKeys();
    void runSearch();
    void refreshDevices();

    void onRenderBefore(ll::event::render::BeforeUIRenderEvent& ev) noexcept;
    void drawFrame(MinecraftUIRenderContext& ctx, float ox, float oy, float sw, float sh, ClientInstance* client);
    void writeDiag(std::string const& line);

    MusicMod* mMod = nullptr;

    ll::event::ListenerPtr mKeyListener{};
    ll::event::ListenerPtr mMouseListener{};
    ll::event::ListenerPtr mRenderListener{};
    ll::event::ListenerPtr mBeforeListener{};
    bool                   mGrabHookInstalled  = false;
    bool                   mFlushHookInstalled = false;

    // The game consumes the queued UI text (MinecraftUIRenderContext::flushText) somewhere inside
    // the frame's UI pass; text queued outside that point never renders on current clients. The
    // render listeners keep mFlushArm true while the panel is open on the HUD in a world, and the
    // flushText hook then draws the panel right before the game consumes the queue - the one spot
    // where queued text is guaranteed to be rendered. The After-render listener is only a
    // fallback for the case where the hook is unavailable.
    bool              mFlushArm = false;
    Clock::time_point mLastFlushDraw{};
    bool              mDiagLogged = false; // one-shot per panel open: render-path diagnostics into LeviMusic.log

    // open/close lifecycle (like the reference)
    std::atomic<bool>    mActive{false};
    std::atomic<bool>    mClosePending{false};
    std::atomic<bool>    mRegrabOnClose{false};
    std::atomic<bool>    mToggleKeyHeld{false};
    std::atomic<unsigned> mHotkeysHeld{0}; // transport hotkey auto-repeat guard (bit 0 pause, 1 skip, 2 stop)
    std::atomic<int64_t> mOpenRequestedAt{0};
    std::atomic<int64_t> mLastFrameAt{0};

    // queued game input, consumed on the render thread
    std::mutex           mKeyMutex;
    std::vector<int>     mKeyQueue;  // raw key codes (hotkey capture, navigation, editing)
    std::vector<wchar_t> mCharQueue; // composed printable characters for text fields

    // ---- UI state (render thread only) -----------------------------------------------------------
    Tab     mTab = TabNow;
    int     mFocusField   = 0; // 0 none, 1 input, 2 search, 3 ytdlp path
    int     mDragSlider   = 0;
    int     mCapturingKey = 0; // 0 none, 1 open, 2 pause, 3 skip, 4 stop
    float   mQueueScroll = 0.0f, mSearchScroll = 0.0f;
    bool    mPrevLeftDown = true;
    Clock::time_point mLastRelease{};

    Field   mInput;  // URL / video ID / free text on the Now Playing tab
    Field   mSearch; // search tab box
    Field   mYtdlp;  // settings tab yt-dlp path
    std::vector<int> mReturnFields; // fields whose Enter was consumed this frame
    bool    mScrubbing  = false;
    float   mScrubValue = 0.0f;

    std::vector<audio::AudioDeviceInfo> mOutputs;
    bool                                mDevicesLoaded = false;

    std::mutex                 mSearchMutex;
    std::vector<yt::TrackInfo> mResults;
    std::string                mSearchStatus;
    std::atomic<bool>          mSearching{false};
};

} // namespace levi_music::ui
