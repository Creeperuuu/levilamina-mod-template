#include "ui/GameUi.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <utility>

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
#include <mc/client/gui/TextAlignment.h>
#include <mc/client/gui/TextMeasureData.h>
#include <mc/client/gui/screens/ScreenView.h>
#include <mc/client/renderer/screen/MinecraftUIRenderContext.h>
#include <mc/deps/core/math/Color.h>
#include <mc/deps/input/MouseAction.h>
#include <mc/deps/input/RectangleArea.h>

namespace levi_music::ui {
namespace {

using Clock = std::chrono::steady_clock;

constexpr auto kHeartbeatTimeout = std::chrono::milliseconds(300); // no frame for this long => the HUD is gone
constexpr auto kOpenRequestLife  = std::chrono::milliseconds(500);
constexpr auto kReleaseRetry     = std::chrono::milliseconds(250);

// Panel size in "design" units. The panel is scaled down uniformly on small screens.
constexpr float kW = 340.f;
constexpr float kH = 252.f;

constexpr int kAlignLeft   = 0;
constexpr int kAlignRight  = 1;
constexpr int kAlignCenter = 2;

// Palette
const ::mce::Color kBg(0.07f, 0.08f, 0.11f, 1.0f);
const ::mce::Color kCard(0.12f, 0.14f, 0.19f, 1.0f);
const ::mce::Color kBtn(0.17f, 0.20f, 0.27f, 1.0f);
const ::mce::Color kBtnHover(0.25f, 0.31f, 0.42f, 1.0f);
const ::mce::Color kAccent(0.22f, 0.56f, 0.90f, 1.0f);
const ::mce::Color kAccentHover(0.30f, 0.65f, 0.96f, 1.0f);
const ::mce::Color kGreen(0.18f, 0.62f, 0.36f, 1.0f);
const ::mce::Color kRed(0.68f, 0.24f, 0.24f, 1.0f);
const ::mce::Color kBorder(0.35f, 0.42f, 0.54f, 1.0f);
const ::mce::Color kText(0.95f, 0.97f, 1.00f, 1.0f);
const ::mce::Color kMuted(0.70f, 0.76f, 0.84f, 1.0f);
const ::mce::Color kWarn(1.00f, 0.78f, 0.32f, 1.0f);
const ::mce::Color kOk(0.45f, 0.86f, 0.52f, 1.0f);
const ::mce::Color kBad(0.95f, 0.38f, 0.38f, 1.0f);
const ::mce::Color kField(0.04f, 0.05f, 0.07f, 1.0f);

std::atomic<int64_t> gGrabBlockedUntil{0};

int64_t toStamp(Clock::time_point t) noexcept { return t.time_since_epoch().count(); }
Clock::time_point fromStamp(int64_t v) noexcept { return Clock::time_point(Clock::duration(v)); }

// While the panel is open the game must not take the mouse back (it does that on its own every few frames).
LL_TYPE_INSTANCE_HOOK(
    LeviMusicGrabMouseHook,
    ll::memory::HookPriority::Normal,
    ClientInstance,
    &ClientInstance::$grabMouse,
    void
) {
    if (toStamp(Clock::now()) < gGrabBlockedUntil.load(std::memory_order_relaxed)) return;
    origin();
}

// ---- text helpers -------------------------------------------------------------------------------
void appendUtf8(std::string& s, wchar_t c) {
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

void popUtf8(std::string& s) {
    while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) s.pop_back();
    if (!s.empty()) s.pop_back();
}

size_t countUtf8(std::string const& s) {
    size_t n = 0;
    for (unsigned char c : s)
        if ((c & 0xC0) != 0x80) ++n;
    return n;
}

// First `maxChars` code points.
std::string headUtf8(std::string const& s, size_t maxChars) {
    size_t n = 0, i = 0;
    for (; i < s.size(); ++i) {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {
            if (n == maxChars) break;
            ++n;
        }
    }
    return s.substr(0, i);
}

// Last `maxChars` code points.
std::string tailUtf8(std::string const& s, size_t maxChars) {
    size_t total = countUtf8(s);
    if (total <= maxChars) return s;
    size_t skip = total - maxChars, n = 0, i = 0;
    for (; i < s.size(); ++i) {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {
            if (n == skip) break;
            ++n;
        }
    }
    return s.substr(i);
}

std::string wideToUtf8(std::wstring const& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string clockStr(int64_t ms) {
    if (ms < 0) ms = 0;
    int64_t s = ms / 1000;
    char    b[32]{};
    if (s >= 3600)
        std::snprintf(b, sizeof(b), "%lld:%02lld:%02lld", (long long)(s / 3600), (long long)(s / 60 % 60), (long long)(s % 60));
    else
        std::snprintf(b, sizeof(b), "%lld:%02lld", (long long)(s / 60), (long long)(s % 60));
    return b;
}

std::string vkName(int vk) {
    if (vk == 0) return "None";
    UINT sc = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
    LONG lp = static_cast<LONG>(sc << 16);
    switch (vk) { // extended keys need bit 24 for GetKeyNameText
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_PRIOR: case VK_NEXT: case VK_END: case VK_HOME:
    case VK_INSERT: case VK_DELETE: case VK_DIVIDE: case VK_NUMLOCK: case VK_RCONTROL: case VK_RMENU:
        lp |= (1 << 24);
        break;
    default: break;
    }
    wchar_t buf[64]{};
    if (GetKeyNameTextW(lp, buf, 64) > 0) return wideToUtf8(buf);
    return "Key " + std::to_string(vk);
}

// Turns a key code into the character it types with the current modifiers / layout (0 if it types none).
wchar_t translateKey(int vk) {
    if (vk <= 0 || vk > 255) return 0;
    BYTE st[256]{};
    auto set = [&](int k) {
        if (GetAsyncKeyState(k) & 0x8000) st[k] = 0x80;
    };
    set(VK_SHIFT); set(VK_LSHIFT); set(VK_RSHIFT);
    set(VK_CONTROL); set(VK_LCONTROL); set(VK_RCONTROL);
    set(VK_MENU); set(VK_LMENU); set(VK_RMENU);
    if (GetKeyState(VK_CAPITAL) & 1) st[VK_CAPITAL] = 1;
    wchar_t buf[8]{};
    UINT    sc = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
    // flag 0x4: do not change the keyboard state (dead keys etc.)
    int n = ToUnicodeEx(static_cast<UINT>(vk), sc, st, buf, 8, 0x4, GetKeyboardLayout(0));
    if (n == 1 && buf[0] >= 32 && buf[0] != 127) return buf[0];
    return 0;
}

bool ctrlHeld() {
    return (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 && (GetAsyncKeyState(VK_MENU) & 0x8000) == 0;
}

// Clipboard text as a single line (line breaks / tabs become spaces, ends trimmed; inner spaces are kept).
std::string clipboardText() {
    std::string out;
    if (!OpenClipboard(nullptr)) return out;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (auto const* p = static_cast<wchar_t const*>(GlobalLock(h))) {
            out = wideToUtf8(p);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    for (char& c : out)
        if (c == '\r' || c == '\n' || c == '\t') c = ' ';
    size_t b = out.find_first_not_of(' ');
    if (b == std::string::npos) return {};
    size_t e = out.find_last_not_of(' ');
    return out.substr(b, e - b + 1);
}

bool isBindable(int vk) {
    if (vk < 8) return false;
    return vk != VK_SHIFT && vk != VK_CONTROL && vk != VK_MENU && vk != VK_LSHIFT && vk != VK_RSHIFT
        && vk != VK_LCONTROL && vk != VK_RCONTROL && vk != VK_LMENU && vk != VK_RMENU && vk != VK_LWIN && vk != VK_RWIN
        && vk != VK_CAPITAL;
}

} // namespace

// =================================================================================================
//  Lifecycle & events
// =================================================================================================
bool GameUi::enable(std::shared_ptr<ll::mod::NativeMod> const& self, Host host) {
    mHost     = std::move(host);
    auto& bus = ll::event::EventBus::getInstance();

    if (!mKeyListener) {
        mKeyListener = bus.emplaceListener<ll::event::KeyInputEvent>(
            [this](ll::event::KeyInputEvent& ev) { onKey(ev); }, ll::event::EventPriority::High, self
        );
    }
    if (!mMouseListener) {
        mMouseListener = bus.emplaceListener<ll::event::MouseInputEvent>(
            [this](ll::event::MouseInputEvent& ev) { onMouse(ev); }, ll::event::EventPriority::High, self
        );
    }
    if (!mRenderListener) {
        mRenderListener = bus.emplaceListener<ll::event::render::AfterUIRenderEvent>(
            [this](ll::event::render::AfterUIRenderEvent& ev) { onRender(ev); }, ll::event::EventPriority::Low, self
        );
    }
    if (!mGrabHookInstalled) mGrabHookInstalled = (LeviMusicGrabMouseHook::hook() == 0);
    return mKeyListener && mMouseListener && mRenderListener;
}

void GameUi::disable() {
    mActive.store(false);
    mClosePending.store(false);
    mOpenRequestedAt.store(0);
    mOpenKeyHeld.store(false);
    gGrabBlockedUntil.store(0);

    if (mGrabHookInstalled) {
        try { LeviMusicGrabMouseHook::unhook(); } catch (...) {}
        mGrabHookInstalled = false;
    }
    auto& bus = ll::event::EventBus::getInstance();
    for (auto* listener : {&mKeyListener, &mMouseListener, &mRenderListener}) {
        if (*listener) {
            try { bus.removeListener(*listener); } catch (...) {}
            listener->reset();
        }
    }
    std::lock_guard<std::mutex> l(mKeyMutex);
    mKeyQueue.clear();
}

void GameUi::requestOpen() noexcept { mOpenRequestedAt.store(toStamp(Clock::now())); }

void GameUi::requestClose(bool regrabMouse) noexcept {
    mActive.store(false);
    gGrabBlockedUntil.store(0);
    mRegrabOnClose.store(regrabMouse);
    mClosePending.store(true);
}

void GameUi::onKey(ll::event::KeyInputEvent& ev) noexcept {
    try {
        int const  code    = ev.keyCode();
        bool const down    = ev.isDown();
        int const  openKey = mHost.cfg ? mHost.cfg->openKey : 0;
        auto const now     = Clock::now();

        if (openKey > 0 && code == openKey && !down) mOpenKeyHeld.store(false);

        if (mActive.load()) {
            // No frame for a while means the HUD is gone (chat, menu, ...): never trap the keyboard.
            if (now - fromStamp(mLastFrameAt.load()) > kHeartbeatTimeout) {
                requestClose(false);
                return;
            }
            if (!down) return;
            ev.cancel();
            KeyEv k;
            k.vk   = code;
            k.ch   = translateKey(code);
            k.ctrl = ctrlHeld();
            std::lock_guard<std::mutex> l(mKeyMutex);
            if (mKeyQueue.size() < 32) mKeyQueue.push_back(k);
            mHeldVk       = code;
            mHeldCh       = k.ch;
            mHeldDownAt   = toStamp(now);
            mHeldRepeatAt = toStamp(now + std::chrono::milliseconds(450));
            return;
        }

        if (!down) return;
        // Panel closed: hotkeys work only while the in-world HUD is on screen (not in chat, menus, ...).
        if (now - fromStamp(mHudSeenAt.load()) > kHeartbeatTimeout) return;
        auto* cfg    = mHost.cfg;
        auto* player = mHost.player;
        if (!cfg || !player) return;
        if (openKey > 0 && code == openKey) {
            if (!mOpenKeyHeld.exchange(true)) requestOpen();
        } else if (cfg->pauseKey > 0 && code == cfg->pauseKey) {
            player->togglePause();
        } else if (cfg->skipKey > 0 && code == cfg->skipKey) {
            player->skip();
        } else if (cfg->stopKey > 0 && code == cfg->stopKey) {
            player->stop();
        }
    } catch (...) {
    }
}

void GameUi::onMouse(ll::event::MouseInputEvent& ev) noexcept {
    try {
        if (!mActive.load()) return;
        auto const now = Clock::now();
        if (now - fromStamp(mLastFrameAt.load()) > kHeartbeatTimeout) {
            requestClose(false);
            return;
        }
        char const btn = ev.actionButtonId();
        if (btn == ::MouseAction::ActionWheel) mWheel.fetch_add(static_cast<int>(ev.buttonData()));
        bool const isBtn = btn == ::MouseAction::ActionLeft || btn == ::MouseAction::ActionRight
                        || btn == ::MouseAction::ActionMiddle || btn == ::MouseAction::ActionX1
                        || btn == ::MouseAction::ActionX2;
        if (isBtn && ev.buttonData() == ::MouseAction::DataUp) return; // let releases through
        ev.cancel(); // no camera movement, no attacking / placing while the panel is open
    } catch (...) {
    }
}

void GameUi::openNow(ClientInstance& client) noexcept {
    auto const now = Clock::now();
    mLastFrameAt.store(toStamp(now));
    mPrevDown = true; // a click that is still held from before must not press a button
    mFocusId = mDragId = 0;
    mCapturingKey = 0;
    mDevicesLoaded = false;
    {
        std::lock_guard<std::mutex> l(mKeyMutex);
        mKeyQueue.clear();
        mHeldVk = 0;
    }
    mWheel.store(0);
    mActive.store(true);
    gGrabBlockedUntil.store(toStamp(now + kHeartbeatTimeout));
    try { client.releaseMouse(); } catch (...) {}
}

void GameUi::finishClose(ClientInstance* client, bool regrabMouse) noexcept {
    gGrabBlockedUntil.store(0);
    mFocusId = mDragId = 0;
    mCapturingKey = 0;
    {
        std::lock_guard<std::mutex> l(mKeyMutex);
        mKeyQueue.clear();
        mHeldVk = 0;
    }
    if (regrabMouse && client) {
        try { client->grabMouse(); } catch (...) {}
    }
}

void GameUi::keepCursorVisible(ClientInstance& client, Clock::time_point now) noexcept {
    CURSORINFO info{};
    info.cbSize = sizeof(info);
    bool const hidden  = GetCursorInfo(&info) && !(info.flags & CURSOR_SHOWING);
    bool       grabbed = false;
    try { grabbed = client.getMouseGrabbed(); } catch (...) {}
    if (!grabbed && !hidden) return;
    static Clock::time_point last{};
    if (now - last < kReleaseRetry) return;
    last = now;
    try { client.releaseMouse(); } catch (...) {}
}

// Some systems deliver the key-down only once; this adds the usual hold-to-repeat for Backspace and characters.
// It stays silent while real repeated key-downs keep arriving (then the OS already repeats).
void GameUi::pollKeyRepeat(Clock::time_point now) {
    std::lock_guard<std::mutex> l(mKeyMutex);
    if (mHeldVk == 0) return;
    if (!(GetAsyncKeyState(mHeldVk) & 0x8000)) {
        mHeldVk = 0;
        return;
    }
    int64_t const t = toStamp(now);
    if (t < mHeldRepeatAt) return;
    if (t - mHeldDownAt < toStamp(Clock::time_point(std::chrono::milliseconds(120)))) return;
    if (mHeldVk != VK_BACK && mHeldCh == 0) return;
    KeyEv k;
    k.vk   = mHeldVk;
    k.ch   = mHeldCh;
    k.ctrl = ctrlHeld();
    if (mKeyQueue.size() < 32) mKeyQueue.push_back(k);
    mHeldRepeatAt = toStamp(now + std::chrono::milliseconds(35));
}

void GameUi::onRender(ll::event::render::AfterUIRenderEvent& ev) noexcept {
    try {
        auto            ref    = ll::service::getClientInstance();
        ClientInstance* client = ref.has_value() ? &ref.value() : nullptr;

        bool menu = false, inWorld = false;
        if (client) {
            menu    = client->isShowingMenu() || client->isShowingPauseScreen();
            inWorld = client->getLocalPlayer() != nullptr && client->getMinecraftGame().isInGame();
        }
        if (mActive.load() && (!client || menu || !inWorld)) requestClose(false);
        if (mClosePending.exchange(false)) {
            finishClose(client, mRegrabOnClose.load() && client && !menu && inWorld);
        }

        if (ev.screenView().getScreenName() != "hud_screen") return;
        if (!client || menu || !inWorld) return;

        auto const now = Clock::now();
        mHudSeenAt.store(toStamp(now));

        if (!mActive.load()) {
            int64_t const req = mOpenRequestedAt.load();
            if (req == 0) return;
            mOpenRequestedAt.store(0);
            if (now - fromStamp(req) > kOpenRequestLife) return;
            openNow(*client);
        }
        mLastFrameAt.store(toStamp(now));
        gGrabBlockedUntil.store(toStamp(now + kHeartbeatTimeout));

        auto&       ctx  = ev.uiRenderContext();
        auto const  clip = ctx.getFullClippingRectangle();
        float const sw   = clip._x1 - clip._x0;
        float const sh   = clip._y1 - clip._y0;
        if (!(sw > 0.f && sh > 0.f)) return;

        mCtx = &ctx;
        mOx  = clip._x0;
        mOy  = clip._y0;
        mS   = std::clamp(std::min((sw - 8.f) / kW, (sh - 8.f) / kH), 0.4f, 1.0f);
        mPx  = std::floor((sw - kW * mS) * 0.5f);
        mPy  = std::floor((sh - kH * mS) * 0.5f);

        // Mouse: polled from Windows, mapped into the UI's coordinate space.
        float mxScreen = -1000.f, myScreen = -1000.f;
        bool  leftNow = false;
        HWND  wnd     = GetForegroundWindow();
        DWORD pid     = 0;
        if (wnd) GetWindowThreadProcessId(wnd, &pid);
        if (wnd && pid == GetCurrentProcessId()) {
            keepCursorVisible(*client, now);
            POINT cur{};
            RECT  rc{};
            if (GetCursorPos(&cur) && ScreenToClient(wnd, &cur) && GetClientRect(wnd, &rc) && rc.right > 0 && rc.bottom > 0) {
                mxScreen = static_cast<float>(cur.x) * sw / static_cast<float>(rc.right);
                myScreen = static_cast<float>(cur.y) * sh / static_cast<float>(rc.bottom);
                bool const swap = GetSystemMetrics(SM_SWAPBUTTON) != 0;
                leftNow         = (GetAsyncKeyState(swap ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
            }
        }
        mMx       = (mxScreen - mPx) / mS;
        mMy       = (myScreen - mPy) / mS;
        mDown     = leftNow;
        mPressed  = leftNow && !mPrevDown;
        mReleased = !leftNow && mPrevDown;
        mPrevDown = leftNow;
        mWheelSteps = mWheel.exchange(0);

        pollKeyRepeat(now);
        mKeys.clear();
        {
            std::lock_guard<std::mutex> l(mKeyMutex);
            mKeys.swap(mKeyQueue);
        }

        mId = 0;
        mSubmittedId = 0;
        mCloseRequested = false;
        drawPanel();

        // Keys no widget wanted: Esc and the open key close the panel.
        int const openKey = mHost.cfg ? mHost.cfg->openKey : 0;
        bool closedByOpenKey = false;
        for (auto const& k : mKeys) {
            if (k.consumed) continue;
            if (k.vk == VK_ESCAPE) mCloseRequested = true;
            if (openKey > 0 && k.vk == openKey) mCloseRequested = closedByOpenKey = true;
        }
        if (mCloseRequested) {
            // The open key is still held down: its OS key repeat must not reopen the panel (cleared on key-up).
            if (closedByOpenKey) mOpenKeyHeld.store(true);
            requestClose(true);
        }
        mCtx->flushText(0.016f, std::nullopt);
        mCtx = nullptr;
    } catch (...) {
        mCtx = nullptr;
    }
}

// =================================================================================================
//  Drawing primitives & widgets
// =================================================================================================
void GameUi::fill(R r, ::mce::Color const& c, float alpha) {
    ::RectangleArea a{};
    a._x0 = mOx + mPx + r.x * mS;
    a._y0 = mOy + mPy + r.y * mS;
    a._x1 = a._x0 + r.w * mS;
    a._y1 = a._y0 + r.h * mS;
    mCtx->fillRectangle(a, c, alpha);
}

void GameUi::outline(R r, ::mce::Color const& c, float alpha) {
    ::RectangleArea a{};
    a._x0 = mOx + mPx + r.x * mS;
    a._y0 = mOy + mPy + r.y * mS;
    a._x1 = a._x0 + r.w * mS;
    a._y1 = a._y0 + r.h * mS;
    mCtx->drawRectangle(a, c, alpha, 1);
}

void GameUi::text(float x, float y, float w, std::string s, ::mce::Color const& c, int align, float scale) {
    if (s.empty()) return;
    auto const         al = static_cast<::ui::TextAlignment>(align);
    ::TextMeasureData  data{scale * mS, 0.0f, true, false, false, al};
    ::CaretMeasureData caret{0, false};
    ::RectangleArea    a{};
    a._x0 = mOx + mPx + x * mS;
    a._y0 = mOy + mPy + y * mS;
    a._x1 = a._x0 + w * mS;
    a._y1 = a._y0 + 10.f * mS;
    mCtx->drawDebugText(a, std::move(s), c, 1.0f, al, data, caret);
}

// Rough width of the debug font; only used to cut long strings, so it errs on the wide side.
std::string GameUi::fit(std::string const& s, float width, float scale) const {
    size_t maxChars = static_cast<size_t>(std::max(1.f, width / (5.8f * scale)));
    if (countUtf8(s) <= maxChars) return s;
    if (maxChars <= 2) return headUtf8(s, maxChars);
    return headUtf8(s, maxChars - 2) + "..";
}

void GameUi::label(float x, float y, float w, std::string s, ::mce::Color const& c, float scale) {
    text(x, y, w, fit(s, w, scale), c, kAlignLeft, scale);
}

bool GameUi::hover(R const& r) const { return mMx >= r.x && mMx < r.x + r.w && mMy >= r.y && mMy < r.y + r.h; }

bool GameUi::button(R r, std::string const& lbl, bool active, ::mce::Color const* bg) {
    ++mId;
    bool const h       = hover(r);
    bool const clicked = h && mPressed;
    ::mce::Color const& base = bg ? *bg : (active ? (h ? kAccentHover : kAccent) : (h ? kBtnHover : kBtn));
    fill(r, base, 0.95f);
    outline(r, kBorder, active ? 0.9f : 0.45f);
    float const sc = 0.8f;
    text(r.x, r.y + (r.h - 9.f * sc) * 0.5f - 1.f, r.w, fit(lbl, r.w - 4.f, sc), kText, kAlignCenter, sc);
    if (clicked) mPressed = false;
    return clicked;
}

bool GameUi::toggleBox(R r, std::string const& lbl, bool on) {
    ++mId;
    bool const h       = hover(r);
    bool const clicked = h && mPressed;
    R const    box{r.x, r.y + (r.h - 11.f) * 0.5f, 11.f, 11.f};
    fill(box, on ? kAccent : (h ? kBtnHover : kBtn), 0.95f);
    outline(box, kBorder, 0.8f);
    if (on) text(box.x, box.y + 1.f, box.w, "x", kText, kAlignCenter, 0.8f);
    label(r.x + 16.f, r.y + (r.h - 9.f * 0.85f) * 0.5f - 1.f, r.w - 16.f, lbl, kText);
    if (clicked) mPressed = false;
    return clicked;
}

GameUi::SliderResult GameUi::slider(R r, float& v, float lo, float hi, float step) {
    int const    id = ++mId;
    SliderResult res;
    R const      hit{r.x, r.y - 3.f, r.w, r.h + 6.f};
    if (hover(hit) && mPressed) {
        mDragId  = id;
        mPressed = false;
    }
    if (mDragId == id) {
        if (mDown) {
            float t  = std::clamp((mMx - r.x) / std::max(1.f, r.w), 0.f, 1.f);
            float nv = lo + t * (hi - lo);
            if (step > 0.f) nv = lo + std::round((nv - lo) / step) * step;
            nv = std::clamp(nv, lo, hi);
            if (nv != v) {
                v           = nv;
                res.changed = true;
            }
        } else {
            mDragId   = 0;
            res.ended = true;
        }
    }
    float const cy = r.y + r.h * 0.5f;
    float const t  = std::clamp((v - lo) / std::max(0.0001f, hi - lo), 0.f, 1.f);
    float const kx = r.x + t * r.w;
    fill({r.x, cy - 2.f, r.w, 4.f}, kBtn, 1.0f);
    fill({r.x, cy - 2.f, std::max(1.f, kx - r.x), 4.f}, kAccent, 1.0f);
    bool const active = hover(hit) || mDragId == id;
    fill({kx - 3.f, cy - 6.f, 6.f, 12.f}, active ? kText : kMuted, 1.0f);
    return res;
}

bool GameUi::textField(R r, std::string& value, std::string const& hint) {
    int const id      = ++mId;
    bool      changed = false;

    if (mPressed) {
        if (hover(r)) {
            mFocusId = id;
            mPressed = false;
        } else if (mFocusId == id) {
            mFocusId = 0;
        }
    }
    bool focused = mFocusId == id;
    if (focused) {
        for (auto& k : mKeys) {
            if (k.consumed) continue;
            if (k.vk == VK_ESCAPE) { // first Esc only leaves the field
                mFocusId   = 0;
                focused    = false;
                k.consumed = true;
                break;
            }
            if (k.vk == VK_RETURN) {
                mSubmittedId = id;
                k.consumed   = true;
            } else if (k.vk == VK_BACK) {
                if (k.ctrl) value.clear();
                else popUtf8(value);
                changed    = true;
                k.consumed = true;
            } else if (k.ctrl && k.vk == 'V') {
                std::string clip = clipboardText();
                if (countUtf8(value) + countUtf8(clip) <= 512) value += clip;
                changed    = true;
                k.consumed = true;
            } else if (k.ctrl) {
                k.consumed = true; // other Ctrl shortcuts do nothing but must not reach the game
            } else if (k.ch != 0) {
                if (countUtf8(value) < 512) appendUtf8(value, k.ch);
                changed    = true;
                k.consumed = true;
            }
        }
    }

    fill(r, kField, 0.95f);
    outline(r, focused ? kAccent : kBorder, focused ? 1.0f : 0.5f);
    float const sc       = 0.85f;
    size_t const maxChars = static_cast<size_t>(std::max(1.f, (r.w - 8.f) / (5.8f * sc)));
    float const ty       = r.y + (r.h - 9.f * sc) * 0.5f - 1.f;
    if (value.empty() && !focused) {
        text(r.x + 4.f, ty, r.w - 8.f, fit(hint, r.w - 8.f, sc), kMuted, kAlignLeft, sc);
    } else {
        bool const blink = (std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count() / 500) % 2 == 0;
        std::string shown = focused ? tailUtf8(value, maxChars - 1) : fit(value, r.w - 8.f, sc);
        if (focused && blink) shown += "_";
        text(r.x + 4.f, ty, r.w - 8.f, std::move(shown), kText, kAlignLeft, sc);
    }
    return changed;
}

void GameUi::saveConfig() {
    if (mHost.saveConfig) mHost.saveConfig();
}

void GameUi::refreshDevices() {
    mOutputs       = audio::listOutputDevices();
    mDevicesLoaded = true;
}

// =================================================================================================
//  Panel
// =================================================================================================
void GameUi::drawPanel() {
    if (!mHost.cfg || !mHost.player) return;

    R const panel{0, 0, kW, kH};
    fill(panel, kBg, 0.93f);
    outline(panel, kBorder, 0.85f);

    // Title bar
    fill({0, 0, kW, 18}, kCard, 0.98f);
    text(8, 5, 200, "Levi Music", kText, kAlignLeft, 0.9f);
    text(kW - 220, 5, 190, "Esc / " + vkName(mHost.cfg->openKey) + " closes", kMuted, kAlignRight, 0.7f);
    if (button({kW - 18, 3, 14, 12}, "X", false, hover({kW - 18, 3, 14, 12}) ? &kRed : nullptr)) mCloseRequested = true;

    // Tabs
    static char const* const names[TabCount] = {"Player", "Queue", "Search", "Audio", "Keys", "Lyrics"};
    float const              tabW            = (kW - 16.f - 4.f * static_cast<float>(TabCount - 1)) / static_cast<float>(TabCount);
    for (int i = 0; i < TabCount; ++i) {
        R const r{8.f + i * (tabW + 4.f), 21, tabW, 14};
        if (button(r, names[i], mTab == i)) {
            mTab           = static_cast<Tab>(i);
            mFocusId       = 0;
            mCapturingKey  = 0;
            mDevicesLoaded = false;
        }
    }

    switch (mTab) {
    case TabPlayer: drawPlayerTab(); break;
    case TabQueue: drawQueueTab(); break;
    case TabSearch: drawSearchTab(); break;
    case TabAudio: drawAudioTab(); break;
    case TabKeys: drawKeysTab(); break;
    case TabLyrics: drawLyricsTab(); break;
    default: break;
    }
}

void GameUi::drawTrackRow(R row, float textW, yt::TrackInfo const& t, std::string const& prefix) {
    fill(row, kCard, 0.95f);
    label(row.x + 5, row.y + 3, textW, prefix + t.title, kText, 0.82f);
    std::string sub = t.author;
    if (t.durationMs > 0) sub += (sub.empty() ? "" : "  -  ") + clockStr(t.durationMs);
    label(row.x + 5, row.y + 14, textW, sub, kMuted, 0.72f);
}

void GameUi::drawPlayerTab() {
    auto&       player = *mHost.player;
    auto&       cfg    = *mHost.cfg;
    auto        s      = player.snapshot();
    float const x = 8, cw = kW - 16;
    float       y = 42;

    // Now playing card
    R const card{x, y, cw, 44};
    fill(card, kCard, 0.95f);
    outline(card, kBorder, 0.4f);
    label(x + 6, y + 4, cw - 12, s.hasCurrent ? s.current.title : "Nothing playing", kText, 0.9f);
    label(x + 6, y + 17, cw - 12, s.hasCurrent ? s.current.author : "Paste a YouTube link or type a search below", kMuted, 0.75f);
    std::string          status;
    ::mce::Color const*  sc = &kMuted;
    if (!s.error.empty()) {
        status = s.error;
        sc     = &kWarn;
    } else if (s.state == player::State::Loading) {
        status = s.status.empty() ? "Loading..." : s.status;
    } else if (s.state == player::State::Paused) {
        status = "Paused";
    } else if (s.state == player::State::Playing) {
        status = "Playing";
        sc     = &kOk;
    }
    if (!s.outputRunning) {
        status = "Audio output is not running - check the device on the Audio tab";
        sc     = &kBad;
    }
    label(x + 6, y + 30, cw - 12, status, *sc, 0.75f);
    y += 50;

    // Input
    int const inputId = mId + 1;
    textField({x, y, cw - 96, 16}, mInputText, "YouTube URL, video ID or search term");
    bool const submit = mSubmittedId == inputId;
    if (button({x + cw - 92, y, 44, 16}, "Play", true, &kGreen) || submit) {
        if (!mInputText.empty()) {
            player.play(mInputText);
            mInputText.clear();
            mFocusId = 0;
        }
    }
    if (button({x + cw - 45, y, 45, 16}, "Queue")) {
        if (!mInputText.empty()) {
            player.enqueue(mInputText);
            mInputText.clear();
        }
    }
    y += 22;

    // Scrubber
    bool const  seekable = (s.state == player::State::Playing || s.state == player::State::Paused) && s.lengthMs > 0;
    float const lengthF  = static_cast<float>(std::max<int64_t>(1, s.lengthMs));
    float       posF     = mScrubbing ? mScrubValue : static_cast<float>(s.positionMs);
    label(x, y, 80, clockStr(static_cast<int64_t>(posF)), kText, 0.8f);
    text(x + cw - 80, y, 80, s.lengthMs > 0 ? clockStr(s.lengthMs) : "--:--", kMuted, kAlignRight, 0.8f);
    y += 11;
    if (seekable) {
        float v   = posF;
        auto  res = slider({x, y, cw, 10}, v, 0.f, lengthF, 0.f);
        if (res.changed) {
            mScrubbing  = true;
            mScrubValue = v;
        }
        if (res.ended && mScrubbing) {
            player.seek(static_cast<int64_t>(mScrubValue));
            mScrubbing = false;
        }
    } else {
        float zero = 0.f;
        slider({x, y, cw, 10}, zero, 0.f, 1.f, 0.f);
        mScrubbing = false;
    }
    y += 16;

    // Transport
    float const bw = (cw - 4.f * 4.f) / 5.f;
    float       bx = x;
    if (button({bx, y, bw, 17}, "-10s")) player.seekRelative(-10000);
    bx += bw + 4;
    if (button({bx, y, bw, 17}, s.state == player::State::Paused ? "Resume" : "Pause", true)) player.togglePause();
    bx += bw + 4;
    if (button({bx, y, bw, 17}, "+10s")) player.seekRelative(10000);
    bx += bw + 4;
    if (button({bx, y, bw, 17}, "Skip")) player.skip();
    bx += bw + 4;
    if (button({bx, y, bw, 17}, "Stop", false, &kRed)) player.stop();
    y += 25;

    // Speed
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "Speed  %.2fx", s.speed);
    label(x, y, 150, buf, kText, 0.82f);
    if (button({x + cw - 34, y - 2, 34, 13}, "1.0x")) {
        player.setSpeed(1.0f);
        saveConfig();
    }
    y += 14;
    {
        float v   = s.speed;
        auto  res = slider({x, y, cw, 10}, v, 0.5f, 2.0f, 0.05f);
        if (res.changed) player.setSpeed(v);
        if (res.ended) saveConfig();
    }
    y += 18;

    // Volume
    std::snprintf(buf, sizeof(buf), "Volume  %d%%", s.volume);
    label(x, y, 150, buf, kText, 0.82f);
    y += 12;
    {
        float v   = static_cast<float>(s.volume);
        auto  res = slider({x, y, cw, 10}, v, 0.f, 200.f, 1.f);
        if (res.changed) player.setVolume(static_cast<int>(std::lround(v)));
        if (res.ended) saveConfig();
    }
    (void)cfg;
}

void GameUi::drawQueueTab() {
    auto&       player = *mHost.player;
    auto        s      = player.snapshot();
    float const x = 8, cw = kW - 16;
    float       y = 42;

    int const n = static_cast<int>(s.queue.size());
    label(x, y + 3, 150, "Up next (" + std::to_string(n) + ")", kMuted, 0.82f);
    if (button({x + cw - 70, y, 70, 14}, "Clear queue", false, &kRed) && n > 0) player.clearQueue();
    y += 20;

    if (n == 0) {
        label(x, y + 4, cw, "The queue is empty. Use Queue on the Player or Search tab.", kMuted);
        return;
    }

    constexpr float rowH    = 28.f;
    float const     areaH   = kH - 8.f - y;
    int const       visible = std::max(1, static_cast<int>(areaH / rowH));
    R const         area{x, y, cw, areaH};
    if (hover(area) && mWheelSteps != 0) mQueueTop -= mWheelSteps;
    mQueueTop = std::clamp(mQueueTop, 0, std::max(0, n - visible));

    bool const  scroll = n > visible;
    float const rowW   = cw - (scroll ? 12.f : 0.f);
    if (scroll) {
        if (button({x + cw - 10, y, 10, 14}, "^")) mQueueTop = std::max(0, mQueueTop - 1);
        if (button({x + cw - 10, y + visible * rowH - 17, 10, 14}, "v")) mQueueTop = std::min(n - visible, mQueueTop + 1);
    }

    int moveFrom = -1, moveTo = -1, playIdx = -1, removeIdx = -1;
    for (int i = mQueueTop; i < std::min(n, mQueueTop + visible); ++i) {
        R const row{x, y + (i - mQueueTop) * rowH, rowW, rowH - 3.f};
        drawTrackRow(row, rowW - 104.f, s.queue[static_cast<size_t>(i)], std::to_string(i + 1) + ".  ");
        float const bx = row.x + row.w - 96.f;
        float const by = row.y + (row.h - 14.f) * 0.5f;
        if (button({bx, by, 14, 14}, "^") && i > 0) { moveFrom = i; moveTo = i - 1; }
        if (button({bx + 16, by, 14, 14}, "v") && i + 1 < n) { moveFrom = i; moveTo = i + 1; }
        if (button({bx + 32, by, 34, 14}, "Play", true)) playIdx = i;
        if (button({bx + 68, by, 28, 14}, "Del", false, &kRed)) removeIdx = i;
    }
    if (moveFrom >= 0) player.moveQueueItem(static_cast<size_t>(moveFrom), static_cast<size_t>(moveTo));
    else if (playIdx >= 0) player.playQueueItem(static_cast<size_t>(playIdx));
    else if (removeIdx >= 0) player.removeQueueItem(static_cast<size_t>(removeIdx));
}

void GameUi::runSearch() {
    std::string q = mSearchText;
    size_t      b = q.find_first_not_of(' ');
    if (b == std::string::npos) return;
    q = q.substr(b, q.find_last_not_of(' ') - b + 1);
    if (mSearching.exchange(true)) return;
    {
        std::lock_guard<std::mutex> l(mSearchMutex);
        mSearchStatus = "Searching...";
        mResults.clear();
    }
    mSearchTop = 0;
    mHost.player->search(q, [this](std::vector<yt::TrackInfo> results, std::string error) {
        std::lock_guard<std::mutex> l(mSearchMutex);
        mResults      = std::move(results);
        mSearchStatus = !error.empty() ? error : (mResults.empty() ? "No results found" : std::string());
        mSearching.store(false);
    });
}

void GameUi::drawSearchTab() {
    auto&       player = *mHost.player;
    float const x = 8, cw = kW - 16;
    float       y = 42;

    int const fieldId = mId + 1;
    textField({x, y, cw - 52, 16}, mSearchText, "Search YouTube");
    bool const submit = mSubmittedId == fieldId;
    if (button({x + cw - 48, y, 48, 16}, "Search", true) || submit) runSearch();
    y += 21;

    std::vector<yt::TrackInfo> results;
    std::string                status;
    {
        std::lock_guard<std::mutex> l(mSearchMutex);
        results = mResults;
        status  = mSearchStatus;
    }
    if (!status.empty()) label(x, y, cw, status, status == "Searching..." ? kMuted : kWarn, 0.8f);
    y += 13;

    int const       n       = static_cast<int>(results.size());
    constexpr float rowH    = 28.f;
    float const     areaH   = kH - 8.f - y;
    int const       visible = std::max(1, static_cast<int>(areaH / rowH));
    R const         area{x, y, cw, areaH};
    if (hover(area) && mWheelSteps != 0) mSearchTop -= mWheelSteps;
    mSearchTop = std::clamp(mSearchTop, 0, std::max(0, n - visible));

    bool const  scroll = n > visible;
    float const rowW   = cw - (scroll ? 12.f : 0.f);
    if (scroll) {
        if (button({x + cw - 10, y, 10, 14}, "^")) mSearchTop = std::max(0, mSearchTop - 1);
        if (button({x + cw - 10, y + visible * rowH - 17, 10, 14}, "v")) mSearchTop = std::min(n - visible, mSearchTop + 1);
    }

    int playIdx = -1, queueIdx = -1;
    for (int i = mSearchTop; i < std::min(n, mSearchTop + visible); ++i) {
        R const row{x, y + (i - mSearchTop) * rowH, rowW, rowH - 3.f};
        drawTrackRow(row, rowW - 84.f, results[static_cast<size_t>(i)], "");
        float const bx = row.x + row.w - 76.f;
        float const by = row.y + (row.h - 14.f) * 0.5f;
        if (button({bx, by, 34, 14}, "Play", true)) playIdx = i;
        if (button({bx + 36, by, 40, 14}, "Queue")) queueIdx = i;
    }
    if (playIdx >= 0) player.playTrackNow(results[static_cast<size_t>(playIdx)]);
    if (queueIdx >= 0) player.enqueueTrack(results[static_cast<size_t>(queueIdx)]);
}

void GameUi::drawAudioTab() {
    auto&       cfg    = *mHost.cfg;
    auto&       player = *mHost.player;
    float const x = 8, cw = kW - 16;
    float       y = 44;
    if (!mDevicesLoaded) refreshDevices();

    label(x, y, cw, "Playback", kMuted, 0.75f);
    y += 12;
    if (toggleBox({x, y, cw, 14}, "Play the next queued track automatically", cfg.autoAdvance)) {
        cfg.autoAdvance = !cfg.autoAdvance;
        saveConfig();
    }
    y += 24;
    {
        label(x, y, cw, "Buffer  " + std::to_string(cfg.bufferSeconds) + " s", kText, 0.82f);
        y += 12;
        float v   = static_cast<float>(cfg.bufferSeconds);
        auto  res = slider({x, y, cw, 10}, v, 1.f, 10.f, 1.f);
        if (res.changed) cfg.bufferSeconds = static_cast<int>(std::lround(v));
        if (res.ended) saveConfig();
        y += 24;
    }

    label(x, y, cw, "Output device", kMuted, 0.75f);
    y += 12;
    {
        int idx = 0;
        for (size_t i = 0; i < mOutputs.size(); ++i)
            if (mOutputs[i].id == cfg.outputDevice) idx = static_cast<int>(i) + 1;
        std::string const name    = idx == 0 ? "System default" : mOutputs[static_cast<size_t>(idx) - 1].name;
        int const         count   = static_cast<int>(mOutputs.size()) + 1;
        bool              changed = false;
        if (button({x, y, 18, 16}, "<")) {
            idx     = (idx + count - 1) % count;
            changed = true;
        }
        R const nr{x + 21, y, cw - 42, 16};
        fill(nr, kCard, 0.95f);
        outline(nr, kBorder, 0.4f);
        label(nr.x + 4, y + (16 - 9.f * 0.82f) * 0.5f - 1.f, nr.w - 8, name, kText, 0.82f);
        if (button({x + cw - 18, y, 18, 16}, ">")) {
            idx     = (idx + 1) % count;
            changed = true;
        }
        if (changed) {
            cfg.outputDevice = idx == 0 ? std::string() : mOutputs[static_cast<size_t>(idx) - 1].id;
            saveConfig();
            player.restartOutput();
        }
        y += 22;
        if (button({x, y, 90, 14}, "Refresh devices")) refreshDevices();
    }
}

void GameUi::drawLyricsTab() {
    auto& cfg = *mHost.cfg;
    float const x = 8.f, cw = kW - 16.f;
    float y = 44.f;
    if (toggleBox({x, y, cw, 14}, "Enable lyrics HUD", cfg.lyricsHudEnabled)) { cfg.lyricsHudEnabled = !cfg.lyricsHudEnabled; saveConfig(); }
    y += 21.f;
    label(x, y, 120, "Horizontal position", kText, 0.78f);
    label(x + cw - 52, y, 52, std::to_string(static_cast<int>(cfg.lyricsHudX * 100.f)) + "%", kMuted, 0.78f); y += 11.f;
    { float v=cfg.lyricsHudX; auto r=slider({x,y,cw,9},v,0.f,1.f,0.01f); if(r.changed) cfg.lyricsHudX=v; if(r.changed||r.ended) saveConfig(); } y+=17.f;
    label(x, y, 120, "Vertical position", kText, 0.78f);
    label(x + cw - 52, y, 52, std::to_string(static_cast<int>(cfg.lyricsHudY * 100.f)) + "%", kMuted, 0.78f); y += 11.f;
    { float v=cfg.lyricsHudY; auto r=slider({x,y,cw,9},v,0.f,1.f,0.01f); if(r.changed) cfg.lyricsHudY=v; if(r.changed||r.ended) saveConfig(); } y+=17.f;
    label(x, y, 100, "Text scale", kText, 0.78f);
    char sb[24]{}; std::snprintf(sb,sizeof(sb),"%.2fx",cfg.lyricsHudScale); label(x+cw-52,y,52,sb,kMuted,0.78f); y+=11.f;
    { float v=cfg.lyricsHudScale; auto r=slider({x,y,cw,9},v,0.6f,2.f,0.05f); if(r.changed) cfg.lyricsHudScale=v; if(r.changed||r.ended) saveConfig(); } y+=17.f;
    if(toggleBox({x,y,cw,14},"Translucent background",cfg.lyricsHudBackground)){cfg.lyricsHudBackground=!cfg.lyricsHudBackground;saveConfig();} y+=17.f;
    if(toggleBox({x,y,cw,14},"Word-level highlighting (experimental)",cfg.lyricsHudWordSync)){cfg.lyricsHudWordSync=!cfg.lyricsHudWordSync;saveConfig();} y+=19.f;
    label(x,y,cw,"Current-line format (use {currLrc} for lyrics)",kMuted,0.72f); y+=12.f;
    if(textField({x,y,cw,17},cfg.lyricsHudPrefix,"lyrics: \"§l> {currLrc} < §r\"")) saveConfig();
    y+=20.f; label(x,y,cw,"Example: §l> Hello world < §r",kMuted,0.72f);
}

void GameUi::drawKeysTab() {
    auto&       cfg = *mHost.cfg;
    float const x = 8, cw = kW - 16;
    float       y = 44;

    label(x, y, cw, "Optional yt-dlp fallback (only used if the built-in methods fail)", kMuted, 0.75f);
    y += 12;
    if (textField({x, y, cw, 16}, cfg.ytdlpPath, "Path to yt-dlp.exe (leave empty to never use it)")) saveConfig();
    y += 28;

    label(x, y, cw, "Hotkeys: click a key box, then press the key. Esc cancels, Backspace clears.", kMuted, 0.75f);
    y += 16;

    struct Row {
        char const* name;
        int*        key;
        int         id;
    };
    Row rows[4] = {{"Open / close this panel", &cfg.openKey, 1},
                   {"Pause / resume", &cfg.pauseKey, 2},
                   {"Next track", &cfg.skipKey, 3},
                   {"Stop", &cfg.stopKey, 4}};
    for (auto& r : rows) {
        label(x, y + 3, cw - 130, r.name, kText, 0.85f);
        bool const  capturing = mCapturingKey == r.id;
        std::string kt        = capturing ? "Press a key..." : vkName(*r.key);
        if (button({x + cw - 120, y, 120, 16}, kt, capturing)) mCapturingKey = capturing ? 0 : r.id;
        if (capturing) {
            for (auto& k : mKeys) {
                if (k.consumed) continue;
                k.consumed = true; // every key goes to the capture while it is active
                if (k.vk == VK_ESCAPE) {
                    mCapturingKey = 0;
                } else if (k.vk == VK_BACK) {
                    *r.key        = r.id == 1 ? 119 : 0; // the open key can never be unbound (reset to F8)
                    mCapturingKey = 0;
                    saveConfig();
                } else if (isBindable(k.vk)) {
                    *r.key        = k.vk;
                    mCapturingKey = 0;
                    saveConfig();
                }
                break;
            }
        }
        y += 22;
    }
    y += 4;
    label(x, y, cw, "Hotkeys work while the game HUD is showing (not in chat or menus).", kMuted, 0.72f);
}

} // namespace levi_music::ui
