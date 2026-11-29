#include "ui/VoiceGui.h"

#include <algorithm>
#include <cmath>
#include <cwchar>

#include <windows.h>
#include <windowsx.h>

#include "audio/WasapiCommon.h"
#include "net/VoiceClient.h"
#include "ui/GameWindow.h"
#include "voice/VoiceSession.h"

namespace levi_voicechat::ui {

namespace {

constexpr wchar_t  ClassName[]    = L"LeviVoiceChatGui";
constexpr UINT_PTR TimerId        = 1;
constexpr UINT     WM_GUI_TOGGLE  = WM_APP + 1;
VoiceGui*          gSelf          = nullptr; // single GUI instance

// Logical (unscaled) layout.
constexpr int W = 560, H = 500, TitleH = 44, TabH = 38, PadX = 24, ContentW = W - 2 * PadX;
constexpr int PlayerRowH = 62;

// Palette.
constexpr COLORREF CBg     = RGB(34, 34, 38);
constexpr COLORREF CTitle  = RGB(24, 24, 27);
constexpr COLORREF CBtn    = RGB(72, 72, 80);
constexpr COLORREF CBtnHot = RGB(96, 96, 106);
constexpr COLORREF COn     = RGB(44, 150, 84);
constexpr COLORREF COnHot  = RGB(58, 178, 102);
constexpr COLORREF CDanger = RGB(170, 58, 58);
constexpr COLORREF CDangerHot = RGB(200, 72, 72);
constexpr COLORREF CText   = RGB(235, 235, 238);
constexpr COLORREF CDim    = RGB(150, 150, 162);
constexpr COLORREF CAccent = RGB(90, 220, 110);
constexpr COLORREF CWarn   = RGB(255, 200, 40);
constexpr COLORREF CTrack  = RGB(58, 58, 66);

enum class Style { Normal, On, Danger };

HFONT uiFont(int px, bool bold) {
    return CreateFontW(
        -std::max(px, 8), 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI"
    );
}

void fillRect(HDC dc, RECT const& r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

void roundRect(HDC dc, RECT const& r, COLORREF c, int radius) {
    HGDIOBJ ob = SelectObject(dc, GetStockObject(DC_BRUSH));
    HGDIOBJ op = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, c);
    SetDCPenColor(dc, c);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, ob);
    SelectObject(dc, op);
}

void circle(HDC dc, int cx, int cy, int radius, COLORREF c) {
    HGDIOBJ ob = SelectObject(dc, GetStockObject(DC_BRUSH));
    HGDIOBJ op = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, c);
    SetDCPenColor(dc, c);
    Ellipse(dc, cx - radius, cy - radius, cx + radius, cy + radius);
    SelectObject(dc, ob);
    SelectObject(dc, op);
}

void drawText(HDC dc, std::wstring const& s, RECT r, COLORREF c, UINT align) {
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    DrawTextW(dc, s.c_str(), static_cast<int>(s.size()), &r, align | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
}

std::wstring fmt(wchar_t const* f, double v) {
    wchar_t buf[48];
    swprintf_s(buf, f, v);
    return buf;
}

std::wstring toWide(std::string const& s) { return audio::utf8ToWide(s); }

std::wstring keyName(int vk) {
    UINT sc = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
    LONG lp = static_cast<LONG>(sc << 16);
    switch (vk) { // extended keys
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_PRIOR: case VK_NEXT: case VK_END: case VK_HOME:
    case VK_INSERT: case VK_DELETE: case VK_RCONTROL: case VK_RMENU: case VK_DIVIDE: case VK_NUMLOCK:
        lp |= (1 << 24);
        break;
    default: break;
    }
    wchar_t buf[64] = {};
    if (GetKeyNameTextW(lp, buf, 64) > 0) return buf;
    return L"Key " + std::to_wstring(vk);
}

} // namespace

// ------------------------------------------------------------------------------------------------
// lifecycle
// ------------------------------------------------------------------------------------------------

void VoiceGui::start(voice::VoiceSession* session, GuiConfig const& cfg, GuiCallbacks cb) {
    if (mRun.exchange(true)) return;
    mSession = session;
    mCfg     = cfg;
    mCb      = std::move(cb);
    gSelf    = this;
    mThread  = std::thread([this] { threadMain(); });
}

void VoiceGui::stop() {
    if (!mRun.exchange(false)) return;
    if (HWND h = mHwnd.load()) PostMessageW(h, WM_CLOSE, 0, 0);
    if (mThread.joinable()) mThread.join();
    gSelf = nullptr;
}

void VoiceGui::toggle() {
    if (HWND h = mHwnd.load()) PostMessageW(h, WM_GUI_TOGGLE, 0, 0);
}

LRESULT CALLBACK VoiceGui::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (gSelf) return gSelf->handle(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void VoiceGui::threadMain() {
    HINSTANCE   inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = &VoiceGui::wndProc;
    wc.hInstance     = inst;
    wc.lpszClassName = ClassName;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, ClassName, L"Levi VoiceChat", WS_POPUP, 0, 0, W, H, nullptr,
        nullptr, inst, nullptr
    );
    if (!hwnd) {
        UnregisterClassW(ClassName, inst);
        mRun = false;
        return;
    }
    SetLayeredWindowAttributes(hwnd, 0, 244, LWA_ALPHA);
    mHwnd = hwnd;
    SetTimer(hwnd, TimerId, 33, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    mHwnd = nullptr;
    UnregisterClassW(ClassName, inst);
}

// ------------------------------------------------------------------------------------------------
// open / close / hotkeys
// ------------------------------------------------------------------------------------------------

void VoiceGui::open() {
    HWND self = mHwnd.load();
    if (!self || mOpen.load()) return;

    mGame = findGameWindow();
    RECT  cr{0, 0, 1280, 720};
    POINT tl{0, 0};
    if (mGame && IsWindow(mGame)) {
        GetClientRect(mGame, &cr);
        ClientToScreen(mGame, &tl);
    } else {
        cr.right  = GetSystemMetrics(SM_CXSCREEN);
        cr.bottom = GetSystemMetrics(SM_CYSCREEN);
    }
    int gw = cr.right - cr.left, gh = cr.bottom - cr.top;

    float dpi = static_cast<float>(GetDpiForSystem()) / 96.0f;
    mScale    = std::clamp(mCfg.scale, 0.5f, 3.0f) * std::max(dpi, 1.0f);
    mScale    = std::min(mScale, std::min(static_cast<float>(gw - 20) / W, static_cast<float>(gh - 20) / H)); // fit
    mScale    = std::max(mScale, 0.5f);

    int pw = u(W), ph = u(H);
    int x  = tl.x + (gw - pw) / 2;
    int y  = tl.y + (gh - ph) / 2;

    mTab    = Tab::Settings;
    mScroll = 0;
    mRebind = false;
    mDragId = None;
    mMsg.clear();
    mMouse = {-1, -1};

    ClipCursor(nullptr); // the game confines the cursor to its window while playing
    SetWindowPos(self, HWND_TOPMOST, x, y, pw, ph, SWP_SHOWWINDOW);
    SetForegroundWindow(self);
    SetFocus(self);
    mOpen = true;
    if (mCb.openChanged) mCb.openChanged(true);
}

void VoiceGui::close(bool refocusGame) {
    HWND self = mHwnd.load();
    if (!self || !mOpen.exchange(false)) return;
    if (GetCapture() == self) ReleaseCapture();
    mDragId = None;
    mRebind = false;
    ShowWindow(self, SW_HIDE);
    if (mCb.openChanged) mCb.openChanged(false);
    if (refocusGame && mGame && IsWindow(mGame)) SetForegroundWindow(mGame);
}

void VoiceGui::tick() {
    HWND self = mHwnd.load();
    if (!self || !mSession) return;
    bool fg = processIsForeground();

    // Open/close key. While the GUI is open it owns the keyboard focus, so closing is handled in
    // onKeyDown; mPrevToggle stops the held key from immediately re-opening it.
    if (mCfg.toggleKey > 0) {
        bool down = (GetAsyncKeyState(mCfg.toggleKey) & 0x8000) != 0;
        if (!down) mPrevToggle = false;
        else if (!mPrevToggle) {
            mPrevToggle = true;
            if (fg && !mOpen.load()) open();
        }
    }
    if (mCfg.muteKey > 0) {
        bool down = (GetAsyncKeyState(mCfg.muteKey) & 0x8000) != 0;
        if (!down) mPrevMute = false;
        else if (!mPrevMute) {
            mPrevMute = true;
            if (fg && !mRebind) {
                auto& m = mSession->settings().micMuted;
                m       = !m.load();
            }
        }
    }

    if (mOpen.load()) {
        if (!fg || !mGame || !IsWindow(mGame) || IsIconic(mGame)) { // alt-tabbed away / minimised
            close(false);
            return;
        }
        InvalidateRect(self, nullptr, FALSE);
    }
}

// ------------------------------------------------------------------------------------------------
// messages
// ------------------------------------------------------------------------------------------------

LRESULT VoiceGui::handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TIMER: tick(); return 0;
    case WM_GUI_TOGGLE:
        if (mOpen.load()) close(true);
        else open();
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC         dc = BeginPaint(hwnd, &ps);
        RECT        rc;
        GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left, h = rc.bottom - rc.top;
        if (w > 0 && h > 0) {
            HDC     mem = CreateCompatibleDC(dc);
            HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
            HGDIOBJ old = SelectObject(mem, bmp);
            paint(mem, w, h);
            BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_NCHITTEST: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &p);
        RECT rc;
        GetClientRect(hwnd, &rc);
        if (p.y >= 0 && p.y < u(TitleH) && p.x < rc.right - u(48)) return HTCAPTION; // drag by the title bar
        return HTCLIENT;
    }
    case WM_LBUTTONDOWN: onMouseDown(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); return 0;
    case WM_LBUTTONUP: onMouseUp(); return 0;
    case WM_MOUSEMOVE:
        if (!mTrackingLeave) {
            TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&t);
            mTrackingLeave = true;
        }
        onMouseMove(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        return 0;
    case WM_MOUSELEAVE:
        mTrackingLeave = false;
        mMouse         = {-1, -1};
        return 0;
    case WM_MOUSEWHEEL:
        if (mTab == Tab::Players) mScroll -= (GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA) * u(PlayerRowH);
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: onKeyDown(wp, lp); return 0;
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    default: break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void VoiceGui::onKeyDown(WPARAM vk, LPARAM lp) {
    bool repeat = (lp & (1 << 30)) != 0; // auto-repeat of the key that opened the GUI must not close it
    if (mRebind) {
        if (repeat) return;
        mRebind = false;
        if (vk != VK_ESCAPE) {
            mSession->settings().pttKey = static_cast<int>(vk);
            changed();
        }
        return;
    }
    if (repeat) return;
    if (vk == VK_ESCAPE || (mCfg.toggleKey > 0 && static_cast<int>(vk) == mCfg.toggleKey)) {
        mPrevToggle = true; // the key is still down: do not re-open until it is released
        close(true);
    }
}

void VoiceGui::changed() {
    if (mCb.settingsChanged) mCb.settingsChanged();
}

void VoiceGui::onMouseMove(int x, int y) {
    mMouse = {x, y};
    if (mDragId != None) applyDrag(x);
}

void VoiceGui::onMouseUp() {
    if (mDragId == None) return;
    int id  = mDragId;
    mDragId = None;
    if (GetCapture() == mHwnd.load()) ReleaseCapture();
    if (id == SliderPlayer) mSession->players().save();
    else changed();
}

void VoiceGui::applyDrag(int x) {
    float t = 0.0f;
    if (mDragRect.right > mDragRect.left)
        t = std::clamp(static_cast<float>(x - mDragRect.left) / static_cast<float>(mDragRect.right - mDragRect.left), 0.0f, 1.0f);
    auto& st = mSession->settings();
    auto  snap = [](float v, float target, float range) { return std::fabs(v - target) < range * 0.025f ? target : v; };
    switch (mDragId) {
    case SliderGain: st.micGain = snap(t * 4.0f, 1.0f, 4.0f); break;
    case SliderOutput: st.outputVolume = snap(t * 2.0f, 1.0f, 2.0f); break;
    case SliderThreshold: st.voiceThresholdDb = std::round(-80.0f + t * 80.0f); break;
    case SliderNoise: st.noiseStrength = std::round(t * 20.0f) / 20.0f; break;
    case SliderPlayer: mSession->players().setVolume(mDragPlayer, snap(t * 2.0f, 1.0f, 2.0f)); break;
    default: break;
    }
}

void VoiceGui::onMouseDown(int x, int y) {
    mMouse = {x, y};
    if (mRebind) mRebind = false; // any click cancels a pending key rebind

    Hit const* hit = nullptr;
    for (auto it = mHits.rbegin(); it != mHits.rend(); ++it) {
        if (PtInRect(&it->r, mMouse)) {
            hit = &*it;
            break;
        }
    }
    if (!hit) return;

    auto& st = mSession->settings();
    switch (hit->id) {
    case TabSettings: mTab = Tab::Settings; break;
    case TabPlayers: mTab = Tab::Players; mScroll = 0; break;
    case BtnClose: close(true); break;
    case BtnMute: st.micMuted = !st.micMuted.load(); break;
    case BtnDeafen: st.deafened = !st.deafened.load(); break;
    case BtnActivation:
        st.activation = st.activation.load() == static_cast<int>(voice::Activation::PushToTalk)
                          ? static_cast<int>(voice::Activation::Voice)
                          : static_cast<int>(voice::Activation::PushToTalk);
        changed();
        break;
    case BtnNoise:
        st.noiseSuppression = !st.noiseSuppression.load();
        changed();
        break;
    case BtnPttKey: mRebind = true; break;
    case BtnConnect:
        mMsg.clear();
        if (mSession->active()) {
            if (mCb.disconnect) mCb.disconnect();
        } else if (mCb.connect) {
            auto err = mCb.connect();
            if (!err.empty()) mMsg = toWide(err);
        }
        break;
    case SliderGain:
    case SliderOutput:
    case SliderThreshold:
    case SliderNoise:
    case SliderPlayer:
        mDragId   = hit->id;
        mDragArg  = hit->arg;
        mDragRect = hit->r;
        if (hit->id == SliderPlayer && hit->arg >= 0 && hit->arg < static_cast<int>(mRows.size())) mDragPlayer = mRows[static_cast<size_t>(hit->arg)];
        SetCapture(mHwnd.load());
        applyDrag(x);
        break;
    case BtnPlayerMute:
        if (hit->arg >= 0 && hit->arg < static_cast<int>(mRows.size())) {
            auto const& id = mRows[static_cast<size_t>(hit->arg)];
            mSession->players().setMuted(id, !mSession->players().muted(id));
            mSession->players().save();
        }
        break;
    default: break;
    }
}

// ------------------------------------------------------------------------------------------------
// painting
// ------------------------------------------------------------------------------------------------

void VoiceGui::paint(HDC dc, int w, int h) {
    mHits.clear();
    mRows.clear();
    if (!mSession) return;
    auto& st = mSession->settings();

    HFONT   fTitle = uiFont(u(17), true);
    HFONT   fBody  = uiFont(u(14), false);
    HFONT   fBold  = uiFont(u(14), true);
    HFONT   fSmall = uiFont(u(12), false);
    HGDIOBJ oldF   = SelectObject(dc, fBody);

    RECT all{0, 0, w, h};
    fillRect(dc, all, CBg);

    auto hot = [&](RECT const& r) { return PtInRect(&r, mMouse) != FALSE; };
    auto rect = [&](int x, int y, int ww, int hh) { return RECT{u(x), u(y), u(x + ww), u(y + hh)}; };

    auto button = [&](RECT r, std::wstring const& label, Style style, int id, int arg = 0, RECT const* clip = nullptr) {
        RECT hitR = r;
        if (clip && !IntersectRect(&hitR, &r, clip)) return;
        mHits.push_back({hitR, id, arg});
        bool     hv = hot(hitR);
        COLORREF c  = style == Style::On ? (hv ? COnHot : COn) : style == Style::Danger ? (hv ? CDangerHot : CDanger) : (hv ? CBtnHot : CBtn);
        roundRect(dc, r, c, u(8));
        SelectObject(dc, fBody);
        drawText(dc, label, r, CText, DT_CENTER);
    };

    // x and ww are logical units, yPx is a physical pixel row (so it can follow scrolling).
    auto slider = [&](int x, int yPx, int ww, std::wstring const& label, float value, float lo, float hi, std::wstring const& valueText, int id, int arg, RECT const* clip = nullptr) {
        RECT labelR = {u(x), yPx, u(x + ww), yPx + u(20)};
        SelectObject(dc, fBody);
        drawText(dc, label, labelR, CText, DT_LEFT);
        drawText(dc, valueText, labelR, CDim, DT_RIGHT);
        RECT hitR = {u(x), yPx + u(20), u(x + ww), yPx + u(44)};
        RECT vis  = hitR;
        bool visible = !clip || IntersectRect(&vis, &hitR, clip);
        // The hit rect keeps the full width (value mapping uses it); only its vertical extent is clipped.
        if (visible) mHits.push_back({RECT{hitR.left, vis.top, hitR.right, vis.bottom}, id, arg});
        float t  = std::clamp((value - lo) / (hi - lo), 0.0f, 1.0f);
        int   cy = hitR.top + u(12);
        RECT  bar{hitR.left, cy - u(3), hitR.right, cy + u(3)};
        roundRect(dc, bar, CTrack, u(6));
        RECT fillR{bar.left, bar.top, bar.left + static_cast<int>(static_cast<float>(bar.right - bar.left) * t), bar.bottom};
        if (fillR.right > fillR.left) roundRect(dc, fillR, CAccent, u(6));
        bool active = mDragId == id;
        if (active && id == SliderPlayer) active = arg >= 0 && arg < static_cast<int>(mRows.size()) && mRows[static_cast<size_t>(arg)] == mDragPlayer;
        circle(dc, fillR.right, cy, u(active ? 9 : 8), active ? RGB(255, 255, 255) : RGB(220, 220, 226));
    };

    // ---- title bar ---------------------------------------------------------------------------
    RECT tb{0, 0, w, u(TitleH)};
    fillRect(dc, tb, CTitle);
    SelectObject(dc, fTitle);
    drawText(dc, L"Voice Chat", RECT{u(18), 0, w, u(TitleH)}, CText, DT_LEFT);
    {
        RECT cb{w - u(46), 0, w, u(TitleH)};
        mHits.push_back({cb, BtnClose, 0});
        if (hot(cb)) fillRect(dc, cb, CDangerHot);
        HPEN    pen = CreatePen(PS_SOLID, std::max(2, u(2)), CText);
        HGDIOBJ op  = SelectObject(dc, pen);
        int     cx = (cb.left + cb.right) / 2, cy = (cb.top + cb.bottom) / 2, d = u(7);
        MoveToEx(dc, cx - d, cy - d, nullptr);
        LineTo(dc, cx + d, cy + d);
        MoveToEx(dc, cx + d, cy - d, nullptr);
        LineTo(dc, cx - d, cy + d);
        SelectObject(dc, op);
        DeleteObject(pen);
    }

    // ---- tabs --------------------------------------------------------------------------------
    {
        struct T { Tab tab; int id; wchar_t const* label; int x; } tabs[2] = {
            {Tab::Settings, TabSettings, L"Settings", PadX}, {Tab::Players, TabPlayers, L"Players", PadX + 124}};
        for (auto const& t : tabs) {
            RECT r = rect(t.x, TitleH + 4, 116, TabH - 4);
            mHits.push_back({r, t.id, 0});
            bool sel = mTab == t.tab;
            SelectObject(dc, sel ? fBold : fBody);
            drawText(dc, t.label, r, sel ? CText : (hot(r) ? CText : CDim), DT_CENTER);
            if (sel) fillRect(dc, RECT{r.left, r.bottom - u(3), r.right, r.bottom}, CAccent);
        }
        fillRect(dc, RECT{0, u(TitleH + TabH), w, u(TitleH + TabH) + 1}, RGB(60, 60, 68));
    }

    int const y0 = TitleH + TabH + 14;

    if (mTab == Tab::Settings) {
        bool const active = mSession->active();
        auto const state  = mSession->state();

        // status + connect
        SelectObject(dc, fBody);
        drawText(dc, L"Status", rect(PadX, y0, 80, 30), CDim, DT_LEFT);
        {
            COLORREF c = state == net::VoiceState::Connected ? CAccent : (state == net::VoiceState::Failed ? RGB(235, 90, 90) : CWarn);
            std::wstring s = toWide(net::toString(state));
            SelectObject(dc, fBold);
            drawText(dc, s, rect(PadX + 70, y0, 220, 30), c, DT_LEFT);
        }
        button(rect(W - PadX - 130, y0, 130, 30), active ? L"Disconnect" : L"Connect", active ? Style::Normal : Style::On, BtnConnect);

        // mic level meter
        int ym = y0 + 46;
        SelectObject(dc, fBody);
        drawText(dc, L"Microphone level", rect(PadX, ym, 300, 20), CText, DT_LEFT);
        float db = active ? mSession->micLevelDb() : -90.0f;
        drawText(dc, fmt(L"%.0f dB", db), rect(PadX, ym, ContentW, 20), CDim, DT_RIGHT);
        RECT bar = rect(PadX, ym + 26, ContentW, 12);
        roundRect(dc, bar, CTrack, u(6));
        float f = std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
        RECT  fr{bar.left, bar.top, bar.left + static_cast<int>(static_cast<float>(bar.right - bar.left) * f), bar.bottom};
        if (fr.right > fr.left) roundRect(dc, fr, mSession->transmitting() ? CAccent : RGB(120, 132, 156), u(6));
        bool voiceAct = st.activation.load() == static_cast<int>(voice::Activation::Voice);
        if (voiceAct) {
            float tt = std::clamp((st.voiceThresholdDb.load() + 60.0f) / 60.0f, 0.0f, 1.0f);
            int   tx = bar.left + static_cast<int>(static_cast<float>(bar.right - bar.left) * tt);
            fillRect(dc, RECT{tx - 1, bar.top - u(3), tx + 2, bar.bottom + u(3)}, CWarn);
        }

        // mute / deafen
        int yb = ym + 54;
        bool muted = st.micMuted.load(), deaf = st.deafened.load();
        button(rect(PadX, yb, (ContentW - 16) / 2, 34), muted ? L"Microphone: Muted" : L"Microphone: On", muted ? Style::Danger : Style::On, BtnMute);
        button(rect(PadX + (ContentW + 16) / 2, yb, (ContentW - 16) / 2, 34), deaf ? L"Voice chat: Disabled" : L"Voice chat: Enabled", deaf ? Style::Danger : Style::On, BtnDeafen);

        // activation / ptt key
        int ya = yb + 46;
        button(rect(PadX, ya, (ContentW - 16) / 2, 34), voiceAct ? L"Activation: Voice" : L"Activation: Push-to-talk", Style::Normal, BtnActivation);
        std::wstring pk = mRebind ? L"Press a key... (Esc cancels)" : L"Push-to-talk key: " + keyName(st.pttKey.load());
        button(rect(PadX + (ContentW + 16) / 2, ya, (ContentW - 16) / 2, 34), pk, mRebind ? Style::On : Style::Normal, BtnPttKey);

        // noise suppression: toggle + strength
        int  yn    = ya + 46;
        bool noise = st.noiseSuppression.load();
        int  half  = (ContentW - 16) / 2;
        button(rect(PadX, yn + 10, half, 34), noise ? L"Noise suppression: On" : L"Noise suppression: Off", noise ? Style::On : Style::Normal, BtnNoise);
        float ns = st.noiseStrength.load();
        slider(PadX + half + 16, u(yn), half, L"Suppression strength", ns, 0.0f, 1.0f, fmt(L"%.0f%%", ns * 100.0), SliderNoise, 0);

        // gain / volume / threshold
        int   ys   = yn + 58;
        float gain = st.micGain.load(), outv = st.outputVolume.load();
        slider(PadX, u(ys), half, L"Microphone amplification", gain, 0.0f, 4.0f, fmt(L"%.0f%%", gain * 100.0), SliderGain, 0);
        slider(PadX + half + 16, u(ys), half, L"Voice volume", outv, 0.0f, 2.0f, fmt(L"%.0f%%", outv * 100.0), SliderOutput, 0);
        float thr = st.voiceThresholdDb.load();
        slider(PadX, u(ys + 52), ContentW, voiceAct ? L"Voice activation threshold" : L"Voice activation threshold (used with Voice activation)", thr, -80.0f, 0.0f, fmt(L"%.0f dB", thr), SliderThreshold, 0);

        // footer
        SelectObject(dc, fSmall);
        if (!mMsg.empty()) drawText(dc, mMsg, rect(PadX, H - 30, ContentW, 22), CWarn, DT_LEFT);
        else drawText(dc, L"Esc or the menu key closes this window. Drag the title bar to move it.", rect(PadX, H - 30, ContentW, 22), CDim, DT_LEFT);
    } else {
        // ---- players tab ----------------------------------------------------------------------
        RECT list = rect(0, y0 - 4, W, H - (y0 - 4) - 36);
        auto players = mSession->players().snapshot();
        int  rowH    = u(PlayerRowH);
        int  total   = rowH * static_cast<int>(players.size());
        int  view    = list.bottom - list.top;
        mScroll      = std::clamp(mScroll, 0, std::max(0, total - view));

        SelectObject(dc, fSmall);
        drawText(dc, L"Players you have heard this session. Volume 0-200%; Mute silences a player only for you.", rect(PadX, H - 30, ContentW, 22), CDim, DT_LEFT);
        SelectObject(dc, fBody);

        if (players.empty()) {
            drawText(dc, mSession->active() ? L"Nobody has spoken yet. Players show up here after they talk." : L"Not connected. Connect on the Settings tab first.", list, CDim, DT_CENTER);
        } else {
            HRGN rgn = CreateRectRgn(list.left, list.top, list.right, list.bottom);
            SelectClipRgn(dc, rgn);
            for (size_t i = 0; i < players.size(); ++i) {
                auto const& p = players[i];
                mRows.push_back(p.id);
                int top = list.top - mScroll + static_cast<int>(i) * rowH;
                if (top + rowH < list.top || top > list.bottom) continue;
                RECT rowR{u(PadX - 8), top + u(2), u(W - PadX + 8), top + rowH - u(4)};
                roundRect(dc, rowR, RGB(42, 42, 48), u(8));
                circle(dc, u(PadX + 8), top + u(14), u(5), p.speaking && !p.muted ? CAccent : RGB(84, 84, 92));
                int sliderW = ContentW - 110;
                std::wstring name = toWide(voice::PlayerRegistry::displayName(p)) + (p.inGroup ? L"  (group)" : L"");
                slider(PadX + 22, top + u(4), sliderW - 22, name, p.volume, 0.0f, 2.0f, fmt(L"%.0f%%", p.volume * 100.0), SliderPlayer, static_cast<int>(i), &list);
                RECT mb{u(W - PadX - 90), top + (rowH - u(30)) / 2, u(W - PadX), top + (rowH - u(30)) / 2 + u(30)};
                button(mb, p.muted ? L"Muted" : L"Mute", p.muted ? Style::Danger : Style::Normal, BtnPlayerMute, static_cast<int>(i), &list);
            }
            SelectClipRgn(dc, nullptr);
            DeleteObject(rgn);
            if (total > view) { // scrollbar
                int  th = std::max(u(24), view * view / total);
                int  ty = list.top + (view - th) * mScroll / std::max(1, total - view);
                RECT sb{u(W - 8), ty, u(W - 4), ty + th};
                roundRect(dc, sb, RGB(110, 110, 120), u(4));
            }
        }
    }

    // border
    HBRUSH bb = CreateSolidBrush(RGB(78, 78, 88));
    FrameRect(dc, &all, bb);
    DeleteObject(bb);

    SelectObject(dc, oldF);
    DeleteObject(fTitle);
    DeleteObject(fBody);
    DeleteObject(fBold);
    DeleteObject(fSmall);
}

} // namespace levi_voicechat::ui
