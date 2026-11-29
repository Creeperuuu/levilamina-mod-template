#include "ui/HudOverlay.h"

#include <algorithm>
#include <string>

#include "net/VoiceClient.h"
#include "ui/Draw.h"
#include "voice/VoiceSession.h"

namespace levi_voicechat::ui {

namespace {
constexpr wchar_t ClassName[] = L"LeviVoiceChatHud";
constexpr COLORREF KeyColor   = RGB(255, 0, 255);
constexpr UINT_PTR TimerId    = 1;
HudOverlay* gSelf             = nullptr; // single overlay instance
} // namespace

void HudOverlay::start(voice::VoiceSession* session, HudConfig const& cfg) {
    if (mRun.exchange(true)) return;
    mSession = session;
    mCfg     = cfg;
    gSelf    = this;
    mThread  = std::thread([this] { threadMain(); });
}

void HudOverlay::stop() {
    if (!mRun.exchange(false)) return;
    if (HWND h = mHwnd.load()) PostMessageW(h, WM_CLOSE, 0, 0);
    if (mThread.joinable()) mThread.join();
    gSelf = nullptr;
}

void HudOverlay::setConfig(HudConfig const& cfg) { mCfg = cfg; }

LRESULT CALLBACK HudOverlay::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TIMER:
        if (gSelf) gSelf->tick();
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC         dc = BeginPaint(hwnd, &ps);
        RECT        rc;
        GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left, h = rc.bottom - rc.top;
        if (w > 0 && h > 0 && gSelf) {
            HDC     mem = CreateCompatibleDC(dc);
            HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
            HGDIOBJ old = SelectObject(mem, bmp);
            HBRUSH  bg  = CreateSolidBrush(KeyColor);
            FillRect(mem, &rc, bg);
            DeleteObject(bg);
            gSelf->paint(mem, w, h);
            BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_NCHITTEST: return HTTRANSPARENT;
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    default: break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

HWND HudOverlay::findGameWindow() const {
    struct Ctx {
        HWND  best = nullptr;
        long  bestArea = 0;
        HWND  self;
        DWORD pid;
    } ctx;
    ctx.self = mHwnd.load();
    ctx.pid  = GetCurrentProcessId();
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(lp);
            if (h == c->self || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            if (pid != c->pid) return TRUE;
            wchar_t cls[64] = {};
            GetClassNameW(h, cls, 64);
            if (wcscmp(cls, ClassName) == 0) return TRUE;
            RECT r;
            if (!GetClientRect(h, &r)) return TRUE;
            long area = long(r.right - r.left) * long(r.bottom - r.top);
            if (area > c->bestArea) {
                c->bestArea = area;
                c->best     = h;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx)
    );
    return ctx.best;
}

void HudOverlay::threadMain() {
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = &HudOverlay::wndProc;
    wc.hInstance     = inst;
    wc.lpszClassName = ClassName;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, ClassName, L"Levi VoiceChat HUD",
        WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, inst, nullptr
    );
    if (!hwnd) {
        UnregisterClassW(ClassName, inst);
        mRun = false;
        return;
    }
    SetLayeredWindowAttributes(hwnd, KeyColor, 0, LWA_COLORKEY);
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

void HudOverlay::tick() {
    HWND self = mHwnd.load();
    if (!self) return;

    bool wantVisible = mCfg.enabled && mSession && mSession->active();
    if (wantVisible) {
        if (!mGame || !IsWindow(mGame) || !IsWindowVisible(mGame)) mGame = findGameWindow();
        // Show only while the game (or the overlay) is the foreground window.
        HWND  fg   = GetForegroundWindow();
        DWORD fgPid = 0;
        if (fg) GetWindowThreadProcessId(fg, &fgPid);
        wantVisible = mGame && !IsIconic(mGame) && fgPid == GetCurrentProcessId();
    }
    if (!wantVisible) {
        if (IsWindowVisible(self)) ShowWindow(self, SW_HIDE);
        return;
    }

    RECT cr;
    GetClientRect(mGame, &cr);
    POINT tl{0, 0};
    ClientToScreen(mGame, &tl);
    int w = cr.right - cr.left, h = cr.bottom - cr.top;
    SetWindowPos(self, HWND_TOPMOST, tl.x, tl.y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(self, nullptr, FALSE);
}

void HudOverlay::paint(HDC dc, int w, int h) {
    if (!mSession) return;
    auto& settings = mSession->settings();

    int   icon   = std::max(20, static_cast<int>(h / 28.0f * std::clamp(mCfg.scale, 0.5f, 3.0f)));
    int   pad    = icon / 2;
    int   gap    = icon / 3;
    HFONT font   = makeFont(std::max(12, icon * 2 / 3));
    HGDIOBJ oldF = SelectObject(dc, font);

    // Collect the status icons first so right-aligned corners can compute the row width.
    enum Kind { Mic, Speaker, Warn, Group };
    struct Item { Kind kind; COLORREF color; bool slashed; };
    Item  items[4];
    int   n = 0;

    auto state = mSession->state();
    bool muted = settings.micMuted.load();
    bool deaf  = settings.deafened.load();

    COLORREF micColor = RGB(220, 220, 220);
    if (mSession->transmitting()) micColor = RGB(90, 220, 110);
    items[n++] = {Mic, micColor, muted || deaf};
    if (deaf) items[n++] = {Speaker, RGB(220, 220, 220), true};
    if (state != net::VoiceState::Connected) items[n++] = {Warn, RGB(255, 200, 40), false};

    bool right  = mCfg.position.find("right") != std::string::npos;
    bool bottom = mCfg.position.find("bottom") != std::string::npos;

    int rowW = n * icon + (n - 1) * gap;
    int x0   = right ? w - pad - rowW : pad;
    int y0   = bottom ? h - pad - icon - (bottom ? icon * 2 : 0) : pad; // leave room above the hotbar area

    for (int i = 0; i < n; ++i) {
        int x = x0 + i * (icon + gap);
        switch (items[i].kind) {
        case Mic: drawMicIcon(dc, x, y0, icon, items[i].color, items[i].slashed); break;
        case Speaker: drawSpeakerIcon(dc, x, y0, icon, items[i].color, items[i].slashed); break;
        case Warn: drawWarningIcon(dc, x, y0, icon, items[i].color); break;
        case Group: drawGroupIcon(dc, x, y0, icon, items[i].color); break;
        }
    }

    // Status text next to the icons when something is wrong.
    if (state != net::VoiceState::Connected) {
        std::wstring msg = L"Voice chat: ";
        for (char c : std::string(net::toString(state))) msg.push_back(static_cast<wchar_t>(c));
        int ty = y0 + icon + gap;
        drawOutlinedText(dc, msg, right ? x0 - icon : x0, ty, RGB(255, 200, 40));
    }

    // Speaking players.
    if (mCfg.showSpeakers && !deaf) {
        int rowH = icon + gap / 2;
        int y    = bottom ? y0 - gap - rowH : y0 + icon + (state != net::VoiceState::Connected ? icon + gap : gap * 2);
        for (auto const& p : mSession->players().snapshot()) {
            if (!p.speaking || p.muted) continue;
            std::string name = voice::PlayerRegistry::displayName(p);
            std::wstring wname(name.begin(), name.end());
            SIZE sz{};
            GetTextExtentPoint32W(dc, wname.c_str(), (int)wname.size(), &sz);
            int rowW2 = icon + gap + sz.cx;
            int x     = right ? w - pad - rowW2 : pad;
            drawSoundWaveIcon(dc, x, y, icon, p.inGroup ? RGB(120, 190, 255) : RGB(90, 220, 110));
            drawOutlinedText(dc, wname, x + icon + gap, y + (icon - sz.cy) / 2, RGB(255, 255, 255));
            y += bottom ? -rowH : rowH;
        }
    }

    SelectObject(dc, oldF);
    DeleteObject(font);
}

} // namespace levi_voicechat::ui
