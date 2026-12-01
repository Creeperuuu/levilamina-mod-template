#include "ui/InGameUi.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <ll/api/event/EventBus.h>
#include <ll/api/event/input/KeyInputEvent.h>
#include <ll/api/event/input/MouseInputEvent.h>
#include <ll/api/event/render/UIRenderEvent.h>
#include <ll/api/memory/Hook.h>
#include <ll/api/service/TargetedBedrock.h>

#include <mc/client/game/ClientInstance.h>
#include <mc/client/game/IMinecraftGame.h>
#include <mc/client/gui/CaretMeasureData.h>
#include <mc/client/gui/Font.h>
#include <mc/client/gui/FontRepository.h>
#include <mc/client/gui/TextAlignment.h>
#include <mc/client/gui/TextMeasureData.h>
#include <mc/client/gui/screens/ScreenView.h>
#include <mc/client/renderer/screen/MinecraftUIRenderContext.h>
#include <mc/deps/input/MouseAction.h>
#include <mc/deps/input/RectangleArea.h>

#include "mod/MusicMod.h"

namespace levi_music::ui {

namespace {

using Clock = std::chrono::steady_clock;

constexpr auto kHeartbeatTimeout    = std::chrono::milliseconds(300);
constexpr auto kOpenRequestLifetime = std::chrono::milliseconds(3500);
constexpr auto kReleaseRetry        = std::chrono::milliseconds(250);

constexpr float kPad    = 8.f;
constexpr float kTitleH = 14.f;
constexpr float kTabH   = 14.f;

// Palette (same feel as the old desktop window)
const ::mce::Color cBg(0.07f, 0.08f, 0.11f, 0.92f);
const ::mce::Color cPanel(0.12f, 0.13f, 0.17f, 1.0f);
const ::mce::Color cPanel2(0.18f, 0.20f, 0.26f, 1.0f);
const ::mce::Color cHover(0.24f, 0.30f, 0.40f, 1.0f);
const ::mce::Color cAccent(0.22f, 0.56f, 0.90f, 1.0f);
const ::mce::Color cGreen(0.18f, 0.62f, 0.36f, 1.0f);
const ::mce::Color cRed(0.68f, 0.24f, 0.24f, 1.0f);
const ::mce::Color cYellow(1.00f, 0.78f, 0.32f, 1.0f);
const ::mce::Color cBorder(0.35f, 0.42f, 0.54f, 1.0f);
const ::mce::Color cText(0.95f, 0.97f, 1.00f, 1.0f);
const ::mce::Color cDim(0.70f, 0.76f, 0.84f, 1.0f);

std::atomic<int64_t> gGrabBlockedUntil{0};

// The font used for this frame's text. Set once per frame from the game itself
// (IMinecraftGame::getFontHandle), with the render context's debug font handle as fallback.
// MinecraftUIRenderContext::drawDebugText silently renders nothing on some clients even though
// rectangles drawn through the same context show up, so text goes through the regular
// drawText(Font&, ...) path with a font taken from the game wherever possible.
::Font* gFrameFont = nullptr;

::Font* acquireFont(MinecraftUIRenderContext& ctx, ClientInstance* client) {
    if (client) {
        try {
            // The game's own font repository (IMinecraftGame::getFontRepository): prefer the UI
            // font, fall back to the default font. Both live in FontRepository as FontHandles.
            auto repo = client->getMinecraftGame().getFontRepository().get().get();
            if (repo) {
                if (repo->mUIFontHandle.get().mDefaultFont) return repo->mUIFontHandle.get().mDefaultFont.get();
                if (repo->mFontHandle.get().mDefaultFont) return repo->mFontHandle.get().mDefaultFont.get();
            }
        } catch (...) {
        }
    }
    try {
        auto& dbg = ctx.mDebugTextFontHandle.get();
        if (dbg.mDefaultFont) return dbg.mDefaultFont.get();
    } catch (...) {
    }
    return nullptr;
}

int64_t toStamp(Clock::time_point t) noexcept { return t.time_since_epoch().count(); }
Clock::time_point fromStamp(int64_t v) noexcept { return Clock::time_point(Clock::duration(v)); }

LL_TYPE_INSTANCE_HOOK(
    MusicUiGrabMouseHook,
    ll::memory::HookPriority::Normal,
    ClientInstance,
    &ClientInstance::$grabMouse,
    void
) {
    if (toStamp(Clock::now()) < gGrabBlockedUntil.load(std::memory_order_relaxed)) return;
    origin();
}

// The panel itself, used by the flushText hook below.
InGameUi* gPanelUi = nullptr;

// Draws the panel right before the game consumes the queued UI text. On current clients text
// queued outside the frame's UI pass (e.g. from the after-render event) is consumed without ever
// rendering, while whatever sits in the queue when flushText runs is guaranteed to be drawn -
// this is how the HUD's own text gets on screen.
LL_TYPE_INSTANCE_HOOK(
    MusicUiFlushTextHook,
    ll::memory::HookPriority::Normal,
    MinecraftUIRenderContext,
    &MinecraftUIRenderContext::$flushText,
    void,
    float                                    deltaTime,
    ::std::optional<float>                   obfuscateSwitchTime
) {
    if (gPanelUi) gPanelUi->flushDraw(*this);
    origin(deltaTime, obfuscateSwitchTime);
}

::RectangleArea makeArea(float x0, float y0, float x1, float y1, float ox, float oy) noexcept {
    ::RectangleArea a{};
    a._x0 = x0 + ox;
    a._y0 = y0 + oy;
    a._x1 = x1 + ox;
    a._y1 = y1 + oy;
    return a;
}

void drawFill(MinecraftUIRenderContext& ctx, float x0, float y0, float x1, float y1, float ox, float oy, ::mce::Color const& c, float alpha = 1.0f) {
    ctx.fillRectangle(makeArea(x0, y0, x1, y1, ox, oy), c, alpha);
}

void drawOutline(MinecraftUIRenderContext& ctx, float x0, float y0, float x1, float y1, float ox, float oy, ::mce::Color const& c, float alpha = 1.0f) {
    ctx.drawRectangle(makeArea(x0, y0, x1, y1, ox, oy), c, alpha, 1);
}

void drawText(
    MinecraftUIRenderContext& ctx,
    float               x,
    float               y,
    float               w,
    float               h,
    float               ox,
    float               oy,
    std::string         str,
    ::mce::Color const& color,
    float               scale = 0.85f
) {
    ::TextMeasureData data{scale, 0.0f, true, false, false, ::ui::TextAlignment::Left};
    ::CaretMeasureData caret{0, false};

    if (gFrameFont) {
        ctx.drawText(*gFrameFont, makeArea(x, y, x + w, y + h, ox, oy), std::move(str), color, 1.0f, ::ui::TextAlignment::Left, data, caret);
    } else {
        ctx.drawDebugText(makeArea(x, y, x + w, y + h, ox, oy), std::move(str), color, 1.0f, ::ui::TextAlignment::Left, data, caret);
    }
}

// ---- utf8 helpers ------------------------------------------------------------------------------

size_t utf8Next(std::string const& s, size_t i) {
    if (i >= s.size()) return s.size();
    ++i;
    while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) ++i;
    return i;
}

size_t utf8Prev(std::string const& s, size_t i) {
    if (i == 0) return 0;
    --i;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    return i;
}

size_t utf8Len(std::string const& s) {
    size_t n = 0;
    for (size_t i = 0; i < s.size();) {
        i = utf8Next(s, i);
        ++n;
    }
    return n;
}

// Rough width estimate: Minecraft's glyphs are ~5 px + 1 px spacing at scale 1. Overestimating
// is safe: the field trims what it shows, never what it stores.
float estW(std::string const& s, float scale) { return static_cast<float>(utf8Len(s)) * 5.2f * scale; }

void utf8Append(std::string& s, wchar_t c) {
    if (c < 0x80) {
        s.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        s.push_back(static_cast<char>(0xC0 | (c >> 6)));
        s.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else {
        s.push_back(static_cast<char>(0xE0 | (c >> 12)));
        s.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        s.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
}

std::string clock(int64_t ms) {
    if (ms < 0) ms = 0;
    int64_t s = ms / 1000;
    char    b[32];
    if (s >= 3600) std::snprintf(b, sizeof(b), "%lld:%02lld:%02lld", (long long)(s / 3600), (long long)(s / 60 % 60), (long long)(s % 60));
    else std::snprintf(b, sizeof(b), "%lld:%02lld", (long long)(s / 60), (long long)(s % 60));
    return b;
}

std::string vkName(int vk) {
    if (vk == 0) return "None";
    wchar_t buf[64] = {};
    UINT    sc      = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
    LONG    lp      = static_cast<LONG>(sc << 16);
    if (vk == VK_LBUTTON) return "Mouse Left";
    if (vk == VK_RBUTTON) return "Mouse Right";
    if (vk == VK_MBUTTON) return "Mouse Middle";
    if (vk >= VK_PRIOR && vk <= VK_DELETE) lp |= (1 << 24);
    if (GetKeyNameTextW(lp, buf, 64) > 0) return audio::wideToUtf8(buf);
    return "Key " + std::to_string(vk);
}

// Clipboard paste; spaces are kept - only line breaks and tabs are dropped.
std::string clipboardText() {
    std::string out;
    if (!OpenClipboard(nullptr)) return out;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (auto const* p = static_cast<wchar_t const*>(GlobalLock(h))) {
            out = audio::wideToUtf8(p);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    std::string t;
    for (char c : out)
        if (c != '\r' && c != '\n' && c != '\t') t.push_back(c);
    return t;
}

} // namespace

// ---- lifecycle ----------------------------------------------------------------------------------

void InGameUi::start(MusicMod* mod) {
    if (mKeyListener) return;
    mMod = mod;
    auto& bus = ll::event::EventBus::getInstance();
    auto  self = ll::mod::NativeMod::current();
    mKeyListener    = bus.emplaceListener<ll::event::KeyInputEvent>(
        [this](ll::event::KeyInputEvent& ev) { onKey(ev); },
        ll::event::EventPriority::High,
        self
    );
    mMouseListener  = bus.emplaceListener<ll::event::MouseInputEvent>(
        [this](ll::event::MouseInputEvent& ev) { onMouse(ev); },
        ll::event::EventPriority::High,
        self
    );
    mRenderListener = bus.emplaceListener<ll::event::render::AfterUIRenderEvent>(
        [this](ll::event::render::AfterUIRenderEvent& ev) { onRender(ev); },
        ll::event::EventPriority::Low,
        self
    );
    mBeforeListener = bus.emplaceListener<ll::event::render::BeforeUIRenderEvent>(
        [this](ll::event::render::BeforeUIRenderEvent& ev) { onRenderBefore(ev); },
        ll::event::EventPriority::Low,
        self
    );
    if (!mGrabHookInstalled) mGrabHookInstalled = (MusicUiGrabMouseHook::hook() == 0);
    if (!mFlushHookInstalled) {
        mFlushHookInstalled = (MusicUiFlushTextHook::hook() == 0);
        writeDiag(mFlushHookInstalled ? "flushText hook installed - the panel will draw at the game's text flush point"
                                      : "flushText hook unavailable - falling back to after-render drawing (text may not show)");
    }
    gPanelUi = this;
}

void InGameUi::stop() {
    mActive.store(false, std::memory_order_relaxed);
    mClosePending.store(false, std::memory_order_relaxed);
    mOpenRequestedAt.store(0, std::memory_order_relaxed);
    mHotkeysHeld.store(0, std::memory_order_relaxed);
    gGrabBlockedUntil.store(0, std::memory_order_relaxed);
    gFrameFont = nullptr;
    gPanelUi   = nullptr;
    mFlushArm  = false;

    if (mGrabHookInstalled) {
        try { MusicUiGrabMouseHook::unhook(); } catch (...) {}
        mGrabHookInstalled = false;
    }
    if (mFlushHookInstalled) {
        try { MusicUiFlushTextHook::unhook(); } catch (...) {}
        mFlushHookInstalled = false;
    }
    auto& bus = ll::event::EventBus::getInstance();
    for (auto* l : {&mKeyListener, &mMouseListener, &mRenderListener, &mBeforeListener}) {
        if (*l) {
            try { bus.removeListener(*l); } catch (...) {}
            l->reset();
        }
    }
}

void InGameUi::toggle() noexcept {
    if (mActive.load(std::memory_order_relaxed)) {
        mActive.store(false, std::memory_order_relaxed);
        mClosePending.store(true, std::memory_order_relaxed);
        mRegrabOnClose.store(true, std::memory_order_relaxed);
    } else {
        mOpenRequestedAt.store(toStamp(Clock::now()), std::memory_order_relaxed);
    }
}

// ---- input events --------------------------------------------------------------------------------

void InGameUi::onKey(ll::event::KeyInputEvent& ev) noexcept {
    try {
        int const  code    = ev.keyCode();
        bool const down    = ev.isDown();
        int const  openKey = mMod ? mMod->getConfig().openKey : 0;

        if (openKey > 0 && code == openKey && !down) mToggleKeyHeld.store(false, std::memory_order_relaxed);

        if (mActive.load(std::memory_order_relaxed)) {
            auto const now = Clock::now();
            if (now - fromStamp(mLastFrameAt.load(std::memory_order_relaxed)) > kHeartbeatTimeout) {
                mActive.store(false, std::memory_order_relaxed);
                mClosePending.store(true, std::memory_order_relaxed);
                mRegrabOnClose.store(false, std::memory_order_relaxed);
                return;
            }
            if (!down) return;
            ev.cancel(); // the panel owns the keyboard while it is open
            {
                std::lock_guard<std::mutex> lock(mKeyMutex);
                if (mKeyQueue.size() < 32) mKeyQueue.push_back(code);
            }
            // Compose a printable character for the text fields. ToUnicodeEx honours the real
            // keyboard layout, so spaces and symbols work on any layout.
            BYTE state[256]{};
            if (GetKeyboardState(state)) {
                wchar_t buf[4]{};
                int n = ToUnicodeEx(static_cast<UINT>(code), MapVirtualKeyW(static_cast<UINT>(code), MAPVK_VK_TO_VSC), state, buf, 4, 0, nullptr);
                if (n >= 1 && buf[0] >= 32) {
                    std::lock_guard<std::mutex> lock(mKeyMutex);
                    if (mCharQueue.size() < 32) mCharQueue.push_back(buf[0]);
                }
            }
            return;
        }

        // ---- transport hotkeys (UI closed); held-flag guards against auto-repeat
        if (!down) {
            if (mMod && mMod->getConfig().pauseKey > 0 && code == mMod->getConfig().pauseKey) mHotkeysHeld.fetch_and(~1u);
            if (mMod && mMod->getConfig().skipKey > 0 && code == mMod->getConfig().skipKey) mHotkeysHeld.fetch_and(~2u);
            if (mMod && mMod->getConfig().stopKey > 0 && code == mMod->getConfig().stopKey) mHotkeysHeld.fetch_and(~4u);
            return;
        }
        if (openKey > 0 && code == openKey && !mToggleKeyHeld.exchange(true)) {
            mOpenRequestedAt.store(toStamp(Clock::now()), std::memory_order_relaxed);
            return;
        }
        auto const& cfg = mMod ? mMod->getConfig() : Config{};
        if (cfg.pauseKey > 0 && code == cfg.pauseKey) {
            if (!(mHotkeysHeld.fetch_or(1u) & 1u) && mMod) mMod->getPlayer().togglePause();
        } else if (cfg.skipKey > 0 && code == cfg.skipKey) {
            if (!(mHotkeysHeld.fetch_or(2u) & 2u) && mMod) mMod->getPlayer().skip();
        } else if (cfg.stopKey > 0 && code == cfg.stopKey) {
            if (!(mHotkeysHeld.fetch_or(4u) & 4u) && mMod) mMod->getPlayer().stop();
        }
    } catch (...) {
    }
}

void InGameUi::onMouse(ll::event::MouseInputEvent& ev) noexcept {
    try {
        if (!mActive.load(std::memory_order_relaxed)) return;
        auto const now = Clock::now();
        if (now - fromStamp(mLastFrameAt.load(std::memory_order_relaxed)) > kHeartbeatTimeout) {
            mActive.store(false, std::memory_order_relaxed);
            mClosePending.store(true, std::memory_order_relaxed);
            mRegrabOnClose.store(false, std::memory_order_relaxed);
            return;
        }
        ev.cancel(); // the panel owns the mouse while it is open
    } catch (...) {
    }
}

void InGameUi::openNow(ClientInstance& client) noexcept {
    auto const now = Clock::now();
    mLastFrameAt.store(toStamp(now), std::memory_order_relaxed);
    mCapturingKey = 0;
    mPrevLeftDown = true;
    mDiagLogged   = false;
    {
        std::lock_guard<std::mutex> lock(mKeyMutex);
        mKeyQueue.clear();
        mCharQueue.clear();
    }
    mActive.store(true, std::memory_order_relaxed);
    gGrabBlockedUntil.store(toStamp(now + kHeartbeatTimeout), std::memory_order_relaxed);
    mLastRelease = now;
    try {
        client.releaseMouse();
    } catch (...) {}
}

void InGameUi::finishClose(ClientInstance* client, bool regrabMouse) noexcept {
    mCapturingKey = 0;
    mFocusField   = 0;
    mDragSlider   = 0;
    gGrabBlockedUntil.store(0, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(mKeyMutex);
        mKeyQueue.clear();
        mCharQueue.clear();
    }
    if (regrabMouse && client) {
        try {
            client->grabMouse();
        } catch (...) {}
    }
}

void InGameUi::keepCursorVisible(ClientInstance& client, Clock::time_point now) noexcept {
    CURSORINFO info{};
    info.cbSize     = sizeof(info);
    bool const hidden = GetCursorInfo(&info) && !(info.flags & CURSOR_SHOWING);
    bool       grabbed = false;
    try {
        grabbed = client.getMouseGrabbed();
    } catch (...) {}
    if (!grabbed && !hidden) return;
    if (now - mLastRelease < kReleaseRetry) return;
    mLastRelease = now;
    try {
        client.releaseMouse();
    } catch (...) {}
}

// ---- render --------------------------------------------------------------------------------------

void InGameUi::onRender(ll::event::render::AfterUIRenderEvent& ev) noexcept {
    try {
        auto            ref    = ll::service::getClientInstance();
        ClientInstance* client = ref.has_value() ? &ref.value() : nullptr;

        bool menu    = false;
        bool inWorld = false;
        if (client) {
            menu    = client->isShowingMenu() || client->isShowingPauseScreen();
            inWorld = client->getLocalPlayer() != nullptr && client->getMinecraftGame().isInGame();
        }

        if (mActive.load(std::memory_order_relaxed) && (!client || menu || !inWorld)) {
            mActive.store(false, std::memory_order_relaxed);
            mClosePending.store(true, std::memory_order_relaxed);
            mRegrabOnClose.store(false, std::memory_order_relaxed);
        }
        if (mClosePending.exchange(false, std::memory_order_relaxed)) {
            finishClose(client, mRegrabOnClose.load(std::memory_order_relaxed) && client && !menu && inWorld);
        }

        if (ev.screenView().getScreenName() != "hud_screen") return;
        if (!client || menu || !inWorld) return;

        auto const now = Clock::now();
        if (!mActive.load(std::memory_order_relaxed)) {
            int64_t const req = mOpenRequestedAt.load(std::memory_order_relaxed);
            if (req == 0) return;
            if (now - fromStamp(req) > kOpenRequestLifetime) {
                mOpenRequestedAt.store(0, std::memory_order_relaxed);
                return;
            }
            mOpenRequestedAt.store(0, std::memory_order_relaxed);
            openNow(*client);
        }

        mLastFrameAt.store(toStamp(now), std::memory_order_relaxed);
        gGrabBlockedUntil.store(toStamp(now + kHeartbeatTimeout), std::memory_order_relaxed);

        auto& ctx  = ev.uiRenderContext();
        auto  clip = ctx.getFullClippingRectangle();
        float const ox = clip._x0;
        float const oy = clip._y0;
        float const sw = clip._x1 - clip._x0;
        float const sh = clip._y1 - clip._y0;
        if (!(sw > 0.f && sh > 0.f)) return;

        // The flushText hook draws the panel at the game's text flush point (see flushDraw).
        // Only draw here as a fallback while the hook has not drawn for a while.
        if (now - mLastFlushDraw > std::chrono::milliseconds(200)) {
            drawFrame(ctx, ox, oy, sw, sh, client);
        }
    } catch (...) {
    }
}

void InGameUi::onRenderBefore(ll::event::render::BeforeUIRenderEvent& ev) noexcept {
    try {
        // Keep the flush-point draw armed while the panel is open on the HUD in a world; the
        // flushText hook checks this flag because it has no ScreenView to ask for a screen name.
        mFlushArm = mActive.load(std::memory_order_relaxed) && ev.screenView().getScreenName() == "hud_screen";
        if (!mFlushArm) return;
        auto            ref    = ll::service::getClientInstance();
        ClientInstance* client = ref.has_value() ? &ref.value() : nullptr;
        if (!client || client->isShowingMenu() || client->isShowingPauseScreen()) mFlushArm = false;
        if (mFlushArm && !(client->getLocalPlayer() != nullptr && client->getMinecraftGame().isInGame())) mFlushArm = false;
    } catch (...) {
        mFlushArm = false;
    }
}

// Called from the flushText hook immediately before the game consumes the queued UI text: what
// we queue here is what the game renders this frame.
void InGameUi::flushDraw(MinecraftUIRenderContext& ctx) noexcept {
    try {
        if (!mFlushArm || !mActive.load(std::memory_order_relaxed)) return;
        // One draw per frame: several flushText calls can fire within the same render pass (they
        // arrive microseconds apart), while real frames are >= 4 ms apart even at 240 fps.
        auto const now = Clock::now();
        if (now - mLastFlushDraw < std::chrono::milliseconds(2)) return;
        auto            ref    = ll::service::getClientInstance();
        ClientInstance* client = ref.has_value() ? &ref.value() : nullptr;
        if (!client || client->isShowingMenu() || client->isShowingPauseScreen()) return;
        if (!(client->getLocalPlayer() != nullptr && client->getMinecraftGame().isInGame())) return;

        auto  clip = ctx.getFullClippingRectangle();
        float const ox = clip._x0;
        float const oy = clip._y0;
        float const sw = clip._x1 - clip._x0;
        float const sh = clip._y1 - clip._y0;
        if (!(sw > 0.f && sh > 0.f)) return;

        mLastFrameAt.store(toStamp(Clock::now()), std::memory_order_relaxed);
        if (!mDiagLogged) {
            mDiagLogged = true;
            std::string probe = "no font available";
            gFrameFont        = acquireFont(ctx, client);
            if (gFrameFont) {
                try {
                    probe = "font ok, getLineLength=" + std::to_string(ctx.getLineLength(*gFrameFont, "Levi Music", 0.85f, false));
                } catch (...) {
                    probe = "font present but getLineLength threw";
                }
            }
            writeDiag(probe + "; panel drawn at the game's text flush point (flushText hook)");
            gFrameFont = nullptr;
        }
        gFrameFont = acquireFont(ctx, client);
        drawPanel(ctx, ox, oy, sw, sh);
        gFrameFont      = nullptr;
        mLastFlushDraw = Clock::now();
    } catch (...) {
        gFrameFont = nullptr;
    }
}

void InGameUi::drawFrame(MinecraftUIRenderContext& ctx, float ox, float oy, float sw, float sh, ClientInstance* client) {
    gFrameFont = acquireFont(ctx, client);
    if (!mDiagLogged) {
        mDiagLogged = true;
        std::string probe = "no font available";
        if (gFrameFont) {
            try {
                probe = "font ok, getLineLength=" + std::to_string(ctx.getLineLength(*gFrameFont, "Levi Music", 0.85f, false));
            } catch (...) {
                probe = "font present but getLineLength threw";
            }
        }
        writeDiag(probe + "; flushText hook did not draw; using the after-render fallback");
    }
    drawPanel(ctx, ox, oy, sw, sh);
    gFrameFont = nullptr;
}

void InGameUi::writeDiag(std::string const& line) {
    if (mMod) mMod->writeLog("[ui] " + line);
}

// ---- immediate-mode widgets ----------------------------------------------------------------------

bool InGameUi::button(UiFrame& f, Rect const& r, std::string const& text, bool active, ::mce::Color const& accent) {
    bool const h     = r.contains(f.mx, f.my);
    bool const click = h && f.pressed;
    ::mce::Color const base = active ? accent : (h ? cHover : cPanel2);
    drawFill(f.ctx, r.x0, r.y0, r.x1, r.y1, f.ox, f.oy, base);
    drawOutline(f.ctx, r.x0, r.y0, r.x1, r.y1, f.ox, f.oy, active ? accent : cBorder);
    if (!text.empty()) drawText(f.ctx, r.x0, r.y0, r.w(), r.h(), f.ox, f.oy, text, cText, 0.8f);
    return click;
}

bool InGameUi::toggleRow(UiFrame& f, Rect const& r, std::string const& text, bool on) {
    bool const click = r.contains(f.mx, f.my) && f.pressed;
    drawFill(f.ctx, r.x0, r.y0, r.x1, r.y1, f.ox, f.oy, on ? cAccent : cPanel2);
    drawText(f.ctx, r.x0 + 3.f, r.y0, r.w() - 6.f, r.h(), f.ox, f.oy, on ? "[x] " + text : "[  ] " + text, cText, 0.8f);
    return click;
}

bool InGameUi::slider(UiFrame& f, Rect const& r, int id, float& v, float lo, float hi) {
    bool changed = false;
    if (r.contains(f.mx, f.my) && f.pressed) mDragSlider = id;
    if (mDragSlider == id) {
        if (f.left) {
            float t  = (f.mx - r.x0) / std::max(1.f, r.w());
            t        = std::clamp(t, 0.0f, 1.0f);
            float nv = lo + t * (hi - lo);
            nv       = std::round(nv * 100.0f) / 100.0f;
            if (nv != v) {
                v       = nv;
                changed = true;
            }
        } else {
            mDragSlider = 0;
        }
    }
    float const cy = (r.y0 + r.y1) / 2.f;
    drawFill(f.ctx, r.x0, cy - 1.5f, r.x1, cy + 1.5f, f.ox, f.oy, cPanel2);
    float const t  = std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f);
    float const kx = r.x0 + t * r.w();
    drawFill(f.ctx, r.x0, cy - 1.5f, kx, cy + 1.5f, f.ox, f.oy, cAccent);
    drawFill(f.ctx, kx - 3.f, r.y0, kx + 3.f, r.y1, f.ox, f.oy, (mDragSlider == id || r.contains(f.mx, f.my)) ? ::mce::Color(1.0f, 1.0f, 1.0f, 1.0f) : ::mce::Color(0.85f, 0.87f, 0.9f, 1.0f));
    return changed;
}

void InGameUi::textField(UiFrame& f, Rect const& r, Field& fld, int id, std::string const& hint) {
    bool const focused = mFocusField == id;
    if (f.pressed) {
        if (r.contains(f.mx, f.my)) mFocusField = id;
        else if (focused) mFocusField = 0;
    }
    drawFill(f.ctx, r.x0, r.y0, r.x1, r.y1, f.ox, f.oy, cPanel);
    drawOutline(f.ctx, r.x0, r.y0, r.x1, r.y1, f.ox, f.oy, focused ? cAccent : cBorder);

    // Left-aligned always (the old desktop field flipped to right-aligned while editing). When
    // the text is wider than the box, trim from the head to keep the caret in view; clip the tail.
    float const avail  = r.w() - 6.f;
    std::string const& s = fld.value;
    size_t start = 0;
    while (estW(s.substr(start), 0.8f) > avail && start < fld.caret && start < s.size()) start = utf8Next(s, start);
    size_t end = s.size();
    while (estW(s.substr(start, end - start), 0.8f) > avail && end > start) end = utf8Prev(s, end);

    if (s.empty()) {
        if (!hint.empty()) drawText(f.ctx, r.x0 + 3.f, r.y0, r.w(), r.h(), f.ox, f.oy, hint, cDim, 0.8f);
    } else {
        drawText(f.ctx, r.x0 + 3.f, r.y0, r.w(), r.h(), f.ox, f.oy, s.substr(start, end - start), cText, 0.8f);
    }
    if (focused && (GetTickCount64() / 500) % 2 == 0) {
        float const caretW = estW(s.substr(start, std::min(fld.caret, end) - start), 0.8f);
        drawFill(f.ctx, r.x0 + 3.f + caretW, r.y0 + 2.f, r.x0 + 4.f + caretW, r.y1 - 2.f, f.ox, f.oy, ::mce::Color(1.0f, 1.0f, 1.0f, 1.0f));
    }
}

void InGameUi::drawTrackRow(UiFrame& f, Rect const& row, yt::TrackInfo const& t, std::string const& prefix) {
    drawFill(f.ctx, row.x0, row.y0, row.x1, row.y1, f.ox, f.oy, cPanel);
    drawText(f.ctx, row.x0 + 6.f, row.y0 + 1.f, row.w() - 12.f, 12.f, f.ox, f.oy, prefix + t.title, cText, 0.8f);
    std::string sub = t.author;
    if (t.durationMs > 0) sub += (sub.empty() ? "" : "  -  ") + clock(t.durationMs);
    drawText(f.ctx, row.x0 + 6.f, row.y0 + 14.f, row.w() - 12.f, 10.f, f.ox, f.oy, sub, cDim, 0.7f);
}

// ---- panel --------------------------------------------------------------------------------------

void InGameUi::drawPanel(MinecraftUIRenderContext& ctx, float ox, float oy, float sw, float sh) {
    consumeFrameKeys();

    UiFrame f{ctx, ox, oy, -1000.f, -1000.f, false, false, false, false};
    {
        HWND  wnd = GetForegroundWindow();
        DWORD pid = 0;
        if (wnd) GetWindowThreadProcessId(wnd, &pid);
        if (wnd && pid == GetCurrentProcessId()) {
            if (auto ref = ll::service::getClientInstance(); ref.has_value()) keepCursorVisible(ref.value(), Clock::now());
            POINT cur{};
            RECT  rc{};
            if (GetCursorPos(&cur) && ScreenToClient(wnd, &cur) && GetClientRect(wnd, &rc) && rc.right > 0 && rc.bottom > 0) {
                f.mx = static_cast<float>(cur.x) * sw / static_cast<float>(rc.right);
                f.my = static_cast<float>(cur.y) * sh / static_cast<float>(rc.bottom);
                bool const swap = GetSystemMetrics(SM_SWAPBUTTON) != 0;
                f.left  = (GetAsyncKeyState(swap ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
                f.shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
            }
        }
        f.pressed  = f.left && !mPrevLeftDown;
        f.released = !f.left && mPrevLeftDown;
        mPrevLeftDown = f.left;
    }

    float const pw = std::clamp(sw - 16.f, 60.f, 340.f);
    float const ph = std::clamp(sh - 16.f, 60.f, 500.f);
    float const px0 = std::floor((sw - pw) * 0.5f);
    float const py0 = std::floor((sh - ph) * 0.5f);
    Rect const  panel{px0, py0, px0 + pw, py0 + ph};

    drawFill(ctx, panel.x0, panel.y0, panel.x1, panel.y1, ox, oy, cBg);
    drawOutline(ctx, panel.x0, panel.y0, panel.x1, panel.y1, ox, oy, cBorder);

    // ---- title bar
    drawText(ctx, panel.x0 + kPad, panel.y0 + 1.f, pw - 2.f * kPad, kTitleH, ox, oy, "Levi Music", cText, 0.9f);
    Rect const closeX{panel.x1 - kPad - 10.f, panel.y0 + 2.f, panel.x1 - kPad, panel.y0 + 12.f};
    if (button(f, closeX, "x")) {
        mActive.store(false, std::memory_order_relaxed);
        mClosePending.store(true, std::memory_order_relaxed);
        mRegrabOnClose.store(true, std::memory_order_relaxed);
        return;
    }

    // ---- tabs
    float const tabY = panel.y0 + kTitleH + 2.f;
    float const tabW = (pw - 2.f * kPad - 3.f * 2.f) / 4.f;
    char const* names[4] = {"Now Playing", "Queue", "Search", "Settings"};
    for (int i = 0; i < 4; ++i) {
        float const tx = panel.x0 + kPad + static_cast<float>(i) * (tabW + 2.f);
        Rect tr{tx, tabY, tx + tabW, tabY + kTabH};
        if (button(f, tr, names[i], mTab == i)) mTab = static_cast<Tab>(i);
    }

    Rect const area{panel.x0 + kPad, tabY + kTabH + 4.f, panel.x1 - kPad, panel.y1 - kPad};

    switch (mTab) {
    case TabNow: drawNowTab(f, area); break;
    case TabQueue: drawQueueTab(f, area); break;
    case TabSearch: drawSearchTab(f, area); break;
    case TabSettings: drawSettingsTab(f, area); break;
    }

    if (mDragSlider != 0 && !f.left) mDragSlider = 0;
}

// ---- tabs ----------------------------------------------------------------------------------------

void InGameUi::drawNowTab(UiFrame& f, Rect const& area) {
    auto& player = mMod->getPlayer();
    auto  s      = player.snapshot();
    float x      = area.x0;
    float cw     = area.w();
    float y      = area.y0;

    std::string title = s.hasCurrent ? s.current.title : "Nothing playing";
    drawText(f.ctx, x, y, cw, 12.f, f.ox, f.oy, title, cText, 0.9f);
    y += 13.f;
    std::string sub = s.hasCurrent ? s.current.author : "Paste a YouTube link or search below";
    drawText(f.ctx, x, y, cw, 10.f, f.ox, f.oy, sub, cDim, 0.7f);
    y += 11.f;
    {
        std::string status;
        ::mce::Color sc = cDim;
        if (!s.error.empty()) {
            status = s.error;
            sc     = cYellow;
        } else if (s.state == player::State::Loading) {
            status = s.status.empty() ? "Loading..." : s.status;
        } else if (s.state == player::State::Paused) {
            status = "Paused";
        } else if (s.state == player::State::Playing) {
            status = "Playing";
            sc     = cGreen;
        }
        if (!s.outputRunning) {
            status = "Audio output is not running - check the device in Settings";
            sc     = cRed;
        }
        drawText(f.ctx, x, y, cw, 10.f, f.ox, f.oy, status, sc, 0.7f);
        y += 13.f;
    }

    // ---- input row: field + Play + Queue
    {
        float const bh = 18.f;
        textField(f, Rect{x, y, x + cw - 104.f, y + bh}, mInput, 1, "YouTube URL, video ID or search term");
        bool const submit = std::find(mReturnFields.begin(), mReturnFields.end(), 1) != mReturnFields.end();
        bool const play   = button(f, Rect{x + cw - 100.f, y, x + cw - 52.f, y + bh}, "Play", true, cGreen);
        bool const queue  = button(f, Rect{x + cw - 48.f, y, x + cw, y + bh}, "Queue");
        if ((submit || play) && !mInput.value.empty()) {
            player.play(mInput.value);
            mInput      = Field{};
            mFocusField = 0;
        } else if ((submit || queue) && !mInput.value.empty()) {
            player.enqueue(mInput.value);
            mInput      = Field{};
            mFocusField = 0;
        }
        y += bh + 4.f;
    }

    // ---- scrubber
    {
        bool const seekable = (s.state == player::State::Playing || s.state == player::State::Paused) && s.lengthMs > 0;
        float const lengthF = static_cast<float>(std::max<int64_t>(1, s.lengthMs));
        float const posF    = mScrubbing ? mScrubValue : static_cast<float>(s.positionMs);
        drawText(f.ctx, x, y, 40.f, 10.f, f.ox, f.oy, clock(static_cast<int64_t>(posF)), cText, 0.7f);
        drawText(f.ctx, x + cw - 40.f, y, 40.f, 10.f, f.ox, f.oy, seekable || s.lengthMs > 0 ? clock(s.lengthMs) : "--:--", cDim, 0.7f);
        y += 11.f;
        Rect sr{x, y, x + cw, y + 12.f};
        if (seekable) {
            float v = posF;
            if (slider(f, sr, 900, v, 0.0f, lengthF)) {
                mScrubbing  = true;
                mScrubValue = v;
            }
            if (mScrubbing && !f.left) {
                player.seek(static_cast<int64_t>(mScrubValue));
                mScrubbing = false;
            }
        } else {
            float zero = 0.0f;
            slider(f, sr, 901, zero, 0.0f, 1.0f);
            mScrubbing = false;
        }
        y += 16.f;
    }

    // ---- transport
    {
        float const bh = 20.f;
        float const bw = (cw - 4.f * 3.f) / 5.f;
        float bx = x;
        if (button(f, Rect{bx, y, bx + bw, y + bh}, "-10s")) player.seekRelative(-10000);
        bx += bw + 3.f;
        bool const paused = s.state == player::State::Paused;
        if (button(f, Rect{bx, y, bx + bw, y + bh}, paused ? "Resume" : "Pause", true)) player.togglePause();
        bx += bw + 3.f;
        if (button(f, Rect{bx, y, bx + bw, y + bh}, "+10s")) player.seekRelative(10000);
        bx += bw + 3.f;
        if (button(f, Rect{bx, y, bx + bw, y + bh}, "Skip")) player.skip();
        bx += bw + 3.f;
        if (button(f, Rect{bx, y, bx + bw, y + bh}, "Stop", false, cRed)) player.stop();
        y += bh + 6.f;
    }

    // ---- speed + volume
    {
        char buf[48];
        std::snprintf(buf, sizeof(buf), "Speed  %.2fx", s.speed);
        drawText(f.ctx, x, y, cw, 10.f, f.ox, f.oy, buf, cText, 0.75f);
        y += 11.f;
        float v = s.speed;
        if (slider(f, Rect{x, y, x + cw, y + 12.f}, 902, v, 0.5f, 2.0f)) {
            v = std::round(v * 20.0f) / 20.0f;
            player.setSpeed(v);
        }
        y += 16.f;
        std::snprintf(buf, sizeof(buf), "Volume  %d%%", s.volume);
        drawText(f.ctx, x, y, cw, 10.f, f.ox, f.oy, buf, cText, 0.75f);
        y += 11.f;
        float vol = static_cast<float>(s.volume);
        if (slider(f, Rect{x, y, x + cw, y + 12.f}, 903, vol, 0.0f, 200.0f)) player.setVolume(static_cast<int>(std::lround(vol)));
        y += 16.f;
        if (f.released) mMod->saveConfig();
    }
}

void InGameUi::drawQueueTab(UiFrame& f, Rect const& area) {
    auto& player = mMod->getPlayer();
    auto  s      = player.snapshot();
    float y      = area.y0;

    drawText(f.ctx, area.x0, y, 100.f, 10.f, f.ox, f.oy, "Up next", cDim, 0.75f);
    if (button(f, Rect{area.x1 - 60.f, y, area.x1, y + 14.f}, "Clear", false, cRed) && !s.queue.empty()) player.clearQueue();
    y += 18.f;

    Rect const listArea{area.x0, y, area.x1, area.y1};
    if (s.queue.empty()) {
        drawText(f.ctx, area.x0, y + 4.f, area.w(), 12.f, f.ox, f.oy, "The queue is empty. Use Queue on the Now Playing or Search tab.", cDim, 0.75f);
        mQueueScroll = 0;
        return;
    }

    float const rowH     = 30.f;
    float const contentH = static_cast<float>(s.queue.size()) * rowH;
    mQueueScroll         = std::clamp(mQueueScroll, 0.0f, std::max(0.f, contentH - listArea.h()));

    size_t playIdx = static_cast<size_t>(-1), moveFrom = static_cast<size_t>(-1), moveTo = static_cast<size_t>(-1), removeIdx = static_cast<size_t>(-1);
    float ry = listArea.y0 - mQueueScroll;
    for (size_t i = 0; i < s.queue.size(); ++i) {
        Rect row{listArea.x0, ry, listArea.x1 - 6.f, ry + rowH - 3.f};
        if (row.y1 >= listArea.y0 && row.y0 <= listArea.y1) {
            drawTrackRow(f, Rect{row.x0, row.y0, row.x1 - 96.f, row.y1}, s.queue[i], std::to_string(i + 1) + ".  ");
            float const bx = row.x1 - 92.f;
            float const by = row.y0 + 2.f;
            if (button(f, Rect{bx, by, bx + 12.f, by + 12.f}, "^") && i > 0) { moveFrom = i; moveTo = i - 1; }
            if (button(f, Rect{bx + 14.f, by, bx + 26.f, by + 12.f}, "v") && i + 1 < s.queue.size()) { moveFrom = i; moveTo = i + 1; }
            if (button(f, Rect{bx, by + 13.f, bx + 26.f, by + 25.f}, "Play", true, cGreen)) playIdx = i;
            if (button(f, Rect{bx + 28.f, by, bx + 52.f, by + 12.f}, "Del", false, cRed)) removeIdx = i;
        }
        ry += rowH;
    }
    if (moveFrom != static_cast<size_t>(-1)) player.moveQueueItem(moveFrom, moveTo);
    else if (playIdx != static_cast<size_t>(-1)) player.playQueueItem(playIdx);
    else if (removeIdx != static_cast<size_t>(-1)) player.removeQueueItem(removeIdx);
}

void InGameUi::drawSearchTab(UiFrame& f, Rect const& area) {
    auto& player = mMod->getPlayer();
    float y      = area.y0;

    {
        float const bh = 18.f;
        textField(f, Rect{area.x0, y, area.x0 + area.w() - 52.f, y + bh}, mSearch, 2, "Search YouTube");
        bool const submit  = std::find(mReturnFields.begin(), mReturnFields.end(), 2) != mReturnFields.end();
        bool const pressed = button(f, Rect{area.x1 - 48.f, y, area.x1, y + bh}, mSearching.load() ? "..." : "Search", true);
        if (pressed || submit) runSearch();
        y += bh + 4.f;
    }

    std::vector<yt::TrackInfo> results;
    std::string                status;
    {
        std::lock_guard<std::mutex> l(mSearchMutex);
        results = mResults;
        status  = mSearchStatus;
    }
    if (!status.empty()) {
        drawText(f.ctx, area.x0, y, area.w(), 10.f, f.ox, f.oy, status, status == "Searching..." ? cDim : cYellow, 0.7f);
        y += 12.f;
    }

    Rect const listArea{area.x0, y, area.x1, area.y1};
    if (results.empty()) return;
    float const rowH     = 30.f;
    float const contentH = static_cast<float>(results.size()) * rowH;
    mSearchScroll        = std::clamp(mSearchScroll, 0.0f, std::max(0.f, contentH - listArea.h()));

    size_t playIdx = static_cast<size_t>(-1), queueIdx = static_cast<size_t>(-1);
    float ry = listArea.y0 - mSearchScroll;
    for (size_t i = 0; i < results.size(); ++i) {
        Rect row{listArea.x0, ry, listArea.x1 - 6.f, ry + rowH - 3.f};
        if (row.y1 >= listArea.y0 && row.y0 <= listArea.y1) {
            drawTrackRow(f, Rect{row.x0, row.y0, row.x1 - 70.f, row.y1}, results[i], "");
            float const bx = row.x1 - 66.f;
            float const by = row.y0 + 2.f;
            if (button(f, Rect{bx, by, bx + 30.f, by + 12.f}, "Play", true, cGreen)) playIdx = i;
            if (button(f, Rect{bx + 32.f, by, bx + 66.f, by + 12.f}, "Queue")) queueIdx = i;
        }
        ry += rowH;
    }
    if (playIdx != static_cast<size_t>(-1)) player.playTrackNow(results[playIdx]);
    if (queueIdx != static_cast<size_t>(-1)) player.enqueueTrack(results[queueIdx]);
}

void InGameUi::drawSettingsTab(UiFrame& f, Rect const& area) {
    auto& cfg    = mMod->getConfig();
    auto& player = mMod->getPlayer();
    float x      = area.x0;
    float cw     = area.w();
    float y      = area.y0;
    if (!mDevicesLoaded) refreshDevices();

    drawText(f.ctx, x, y, cw, 10.f, f.ox, f.oy, "Playback", cDim, 0.75f);
    y += 12.f;
    if (toggleRow(f, Rect{x, y, x + cw, y + 14.f}, "Play the next queued track automatically", cfg.autoAdvance)) {
        cfg.autoAdvance = !cfg.autoAdvance;
        mMod->saveConfig();
    }
    y += 18.f;
    {
        char b[64];
        std::snprintf(b, sizeof(b), "Buffer  %d s", cfg.bufferSeconds);
        drawText(f.ctx, x, y, cw, 10.f, f.ox, f.oy, b, cText, 0.75f);
        y += 11.f;
        float v = static_cast<float>(cfg.bufferSeconds);
        if (slider(f, Rect{x, y, x + cw, y + 12.f}, 904, v, 1.0f, 10.0f)) cfg.bufferSeconds = static_cast<int>(std::lround(v));
        y += 16.f;
        if (f.released) mMod->saveConfig();
    }

    drawText(f.ctx, x, y, cw, 10.f, f.ox, f.oy, "Output device", cDim, 0.75f);
    y += 12.f;
    {
        int idx = 0;
        for (size_t i = 0; i < mOutputs.size(); ++i)
            if (audio::wideToUtf8(mOutputs[i].id) == cfg.outputDevice) idx = static_cast<int>(i) + 1;
        std::string name = idx == 0 ? "System default" : mOutputs[static_cast<size_t>(idx) - 1].name;
        int const   n    = static_cast<int>(mOutputs.size()) + 1;
        bool        changed = false;
        if (button(f, Rect{x, y, x + 14.f, y + 16.f}, "<")) {
            idx     = (idx + n - 1) % n;
            changed = true;
        }
        Rect const nr{x + 18.f, y, x + cw - 18.f, y + 16.f};
        drawFill(f.ctx, nr.x0, nr.y0, nr.x1, nr.y1, f.ox, f.oy, cPanel);
        drawText(f.ctx, nr.x0 + 3.f, nr.y0, nr.w() - 6.f, nr.h(), f.ox, f.oy, name, cText, 0.75f);
        if (button(f, Rect{x + cw - 14.f, y, x + cw, y + 16.f}, ">")) {
            idx     = (idx + 1) % n;
            changed = true;
        }
        if (changed) {
            cfg.outputDevice = idx == 0 ? std::string() : mOutputs[static_cast<size_t>(idx) - 1].name;
            mMod->saveConfig();
            player.restartOutput();
        }
        y += 20.f;
        if (button(f, Rect{x, y, x + 80.f, y + 14.f}, "Refresh devices")) refreshDevices();
        y += 18.f;
    }

    drawText(f.ctx, x, y, cw, 10.f, f.ox, f.oy, "Optional yt-dlp fallback (only used if the built-in resolver fails)", cDim, 0.75f);
    y += 12.f;
    {
        if (mFocusField != 3 && mYtdlp.value != cfg.ytdlpPath) mYtdlp = Field{cfg.ytdlpPath, cfg.ytdlpPath.size()};
        textField(f, Rect{x, y, x + cw, y + 16.f}, mYtdlp, 3, "Path to yt-dlp.exe (leave empty to never use it)");
        if (mYtdlp.value != cfg.ytdlpPath) {
            cfg.ytdlpPath = mYtdlp.value;
            mMod->saveConfig();
        }
        y += 20.f;
    }

    drawText(f.ctx, x, y, cw, 10.f, f.ox, f.oy, "Hotkeys (click, then press a key; Esc cancels, Backspace clears)", cDim, 0.75f);
    y += 12.f;
    struct Row { char const* name; int* key; int id; };
    Row rows[4] = {{"Open this window", &cfg.openKey, 1}, {"Pause / resume", &cfg.pauseKey, 2}, {"Next track", &cfg.skipKey, 3}, {"Stop", &cfg.stopKey, 4}};
    for (auto& r : rows) {
        bool const capturing = mCapturingKey == r.id;
        std::string kt = capturing ? "Press a key..." : vkName(*r.key);
        if (button(f, Rect{x + cw - 100.f, y, x + cw, y + 13.f}, kt, capturing)) mCapturingKey = capturing ? 0 : r.id;
        drawText(f.ctx, x, y + 1.f, cw - 104.f, 10.f, f.ox, f.oy, r.name, cText, 0.75f);
        y += 15.f;
    }
}

// ---- keys / search -------------------------------------------------------------------------------

void InGameUi::consumeFrameKeys() {
    std::vector<int>     keys;
    std::vector<wchar_t> chars;
    {
        std::lock_guard<std::mutex> lock(mKeyMutex);
        keys.swap(mKeyQueue);
        chars.swap(mCharQueue);
    }

    // ---- hotkey capture
    if (mCapturingKey != 0) {
        for (int code : keys) {
            auto& cfg   = mMod->getConfig();
            int*  target = mCapturingKey == 1 ? &cfg.openKey : mCapturingKey == 2 ? &cfg.pauseKey : mCapturingKey == 3 ? &cfg.skipKey : &cfg.stopKey;
            if (code == VK_ESCAPE) {
                mCapturingKey = 0;
            } else if (code == VK_BACK) {
                *target       = 0;
                mCapturingKey = 0;
                mMod->saveConfig();
            } else if (code != VK_CONTROL && code != VK_SHIFT && code != VK_MENU && code != VK_LWIN && code != VK_RWIN) {
                *target       = code;
                mCapturingKey = 0;
                mMod->saveConfig();
            }
            break;
        }
        return;
    }

    // ---- text editing
    Field* field = mFocusField == 1 ? &mInput : mFocusField == 2 ? &mSearch : mFocusField == 3 ? &mYtdlp : nullptr;
    bool const ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    for (wchar_t c : chars) {
        if (!field || c < 32) continue;
        utf8Append(field->value, c);
        field->caret = utf8Next(field->value, field->caret);
    }
    bool submitted = false;
    for (int code : keys) {
        if (!field) break;
        switch (code) {
        case VK_BACK:
            if (field->caret > 0) {
                size_t p = utf8Prev(field->value, field->caret);
                field->value.erase(p, field->caret - p);
                field->caret = p;
            }
            break;
        case VK_DELETE:
            if (field->caret < field->value.size()) {
                size_t n = utf8Next(field->value, field->caret);
                field->value.erase(field->caret, n - field->caret);
            }
            break;
        case VK_LEFT: field->caret = utf8Prev(field->value, field->caret); break;
        case VK_RIGHT: field->caret = utf8Next(field->value, field->caret); break;
        case VK_HOME: field->caret = 0; break;
        case VK_END: field->caret = field->value.size(); break;
        case VK_RETURN: submitted = true; break;
        case VK_ESCAPE: mFocusField = 0; field = nullptr; break;
        default:
            if (code == 'V' && ctrl) {
                std::string paste = clipboardText();
                field->value.insert(field->caret, paste);
                field->caret += paste.size();
            }
            break;
        }
    }
    mReturnFields.clear();
    if (submitted && field) mReturnFields.push_back(mFocusField);

    // ---- list scrolling when no field has focus
    if (!field) {
        float const step = 40.f;
        for (int code : keys) {
            if (code == VK_UP) {
                if (mTab == TabQueue) mQueueScroll -= step;
                if (mTab == TabSearch) mSearchScroll -= step;
            } else if (code == VK_DOWN) {
                if (mTab == TabQueue) mQueueScroll += step;
                if (mTab == TabSearch) mSearchScroll += step;
            } else if (code == VK_PRIOR) {
                if (mTab == TabQueue) mQueueScroll -= 120.f;
                if (mTab == TabSearch) mSearchScroll -= 120.f;
            } else if (code == VK_NEXT) {
                if (mTab == TabQueue) mQueueScroll += 120.f;
                if (mTab == TabSearch) mSearchScroll += 120.f;
            } else if (code == VK_ESCAPE) {
                mActive.store(false, std::memory_order_relaxed);
                mClosePending.store(true, std::memory_order_relaxed);
                mRegrabOnClose.store(true, std::memory_order_relaxed);
                break;
            }
        }
    }
}

void InGameUi::runSearch() {
    std::string q = mSearch.value;
    if (q.empty() || mSearching.exchange(true)) return;
    {
        std::lock_guard<std::mutex> l(mSearchMutex);
        mSearchStatus = "Searching...";
        mResults.clear();
    }
    mSearchScroll = 0.0f;
    mMod->getPlayer().search(q, [this](std::vector<yt::TrackInfo> res, std::string err) {
        {
            std::lock_guard<std::mutex> l(mSearchMutex);
            mResults      = std::move(res);
            mSearchStatus = err;
        }
        mSearching = false;
    });
}

void InGameUi::refreshDevices() {
    mOutputs       = audio::listAudioDevices(eRender);
    mDevicesLoaded = true;
}

} // namespace levi_music::ui
