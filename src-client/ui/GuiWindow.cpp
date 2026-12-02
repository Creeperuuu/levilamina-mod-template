#include "ui/GuiWindow.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "mod/MusicMod.h"
#include "ui/Draw.h"

namespace levi_music::ui {

namespace {
constexpr wchar_t ClassName[] = L"LeviMusicGui";
GuiWindow*        gSelf       = nullptr;
constexpr UINT_PTR TimerId    = 1;
constexpr UINT     WM_TOGGLE  = WM_APP + 1;

constexpr COLORREF cBg     = RGB(30, 32, 38);
constexpr COLORREF cPanel  = RGB(44, 47, 56);
constexpr COLORREF cPanel2 = RGB(58, 62, 74);
constexpr COLORREF cAccent = RGB(80, 160, 250);
constexpr COLORREF cGreen  = RGB(90, 210, 110);
constexpr COLORREF cRed    = RGB(230, 70, 70);
constexpr COLORREF cYellow = RGB(255, 200, 40);
constexpr COLORREF cText   = RGB(232, 234, 238);
constexpr COLORREF cDim    = RGB(150, 155, 168);

RECT rc(int x, int y, int w, int h) { return RECT{x, y, x + w, y + h}; }
int  rw(RECT const& r) { return r.right - r.left; }
int  rh(RECT const& r) { return r.bottom - r.top; }

void fill(HDC dc, RECT const& r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}
void fillRound(HDC dc, RECT const& r, COLORREF c, int radius = 8) {
    HBRUSH  b  = CreateSolidBrush(c);
    HPEN    p  = CreatePen(PS_SOLID, 1, c);
    HGDIOBJ ob = SelectObject(dc, b);
    HGDIOBJ op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
}
void textIn(HDC dc, RECT r, std::wstring const& t, COLORREF c, UINT fmt) {
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    DrawTextW(dc, t.c_str(), (int)t.size(), &r, fmt | DT_SINGLELINE | DT_NOPREFIX);
}
std::wstring widen(std::string const& s) { return audio::utf8ToWide(s); }
std::wstring pct(float v) { return std::to_wstring((int)std::lround(v * 100.0f)) + L"%"; }

std::wstring vkName(int vk) {
    if (vk == 0) return L"None";
    wchar_t buf[64] = {};
    UINT    sc      = MapVirtualKeyW((UINT)vk, MAPVK_VK_TO_VSC);
    LONG    lp      = (LONG)(sc << 16);
    if (vk == VK_LBUTTON) return L"Mouse Left";
    if (vk == VK_RBUTTON) return L"Mouse Right";
    if (vk == VK_MBUTTON) return L"Mouse Middle";
    if (vk == VK_XBUTTON1) return L"Mouse 4";
    if (vk == VK_XBUTTON2) return L"Mouse 5";
    if (vk >= VK_PRIOR && vk <= VK_DELETE) lp |= (1 << 24); // extended keys
    if (GetKeyNameTextW(lp, buf, 64) > 0) return buf;
    return L"Key " + std::to_wstring(vk);
}
} // namespace

void GuiWindow::start(MusicMod* mod) {
    if (mRun.exchange(true)) return;
    mMod    = mod;
    gSelf   = this;
    mThread = std::thread([this] { threadMain(); });
}

void GuiWindow::stop() {
    if (!mRun.exchange(false)) return;
    if (HWND h = mHwnd.load()) PostMessageW(h, WM_CLOSE, 0, 0);
    if (mThread.joinable()) mThread.join();
    gSelf = nullptr;
}

void GuiWindow::toggle() {
    if (HWND h = mHwnd.load()) PostMessageW(h, WM_TOGGLE, 0, 0);
}

LRESULT CALLBACK GuiWindow::wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (gSelf) return gSelf->handle(h, m, w, l);
    return DefWindowProcW(h, m, w, l);
}

LRESULT GuiWindow::handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TIMER:
        onTimer();
        return 0;
    case WM_TOGGLE:
        if (IsWindowVisible(hwnd)) {
            ShowWindow(hwnd, SW_HIDE);
        } else {
            ShowWindow(hwnd, SW_SHOW);
            SetForegroundWindow(hwnd);
            mDevicesLoaded = false;
        }
        return 0;
    case WM_MOUSEMOVE:
        mIn.mx = (short)LOWORD(lp);
        mIn.my = (short)HIWORD(lp);
        return 0;
    case WM_LBUTTONDOWN:
        SetCapture(hwnd);
        mIn.down = mIn.pressed = true;
        mIn.mx                 = (short)LOWORD(lp);
        mIn.my                 = (short)HIWORD(lp);
        return 0;
    case WM_LBUTTONUP:
        ReleaseCapture();
        mIn.down     = false;
        mIn.released = true;
        return 0;
    case WM_MOUSEWHEEL: mIn.wheel += GET_WHEEL_DELTA_WPARAM(wp); return 0;
    case WM_SIZE: InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_GETMINMAXINFO: {
        // keep the layout from being squeezed into uselessness
        auto*                                   mmi = reinterpret_cast<MINMAXINFO*>(lp);
        mmi->ptMinTrackSize = {460, 520};
        return 0;
    }
    case WM_CHAR:
        if (wp >= 32 && wp != 127) mIn.typed.push_back((wchar_t)wp);
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: mIn.keys.push_back((int)wp); return 0;
    case WM_CLOSE: // hide instead of destroying unless shutting down
        if (mRun.load()) {
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC         dc = BeginPaint(hwnd, &ps);
        RECT        r;
        GetClientRect(hwnd, &r);
        int     w = rw(r), h = rh(r);
        HDC     mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
        HGDIOBJ old = SelectObject(mem, bmp);
        render(mem, w, h);
        BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    default: break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void GuiWindow::threadMain() {
    HINSTANCE   inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = &GuiWindow::wndProc;
    wc.hInstance     = inst;
    wc.lpszClassName = ClassName;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_THICKFRAME | WS_MAXIMIZEBOX;
    RECT  want  = {0, 0, 500, 560};
    AdjustWindowRect(&want, style, FALSE);
    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST, ClassName, L"Levi Music", style, CW_USEDEFAULT, CW_USEDEFAULT, rw(want), rh(want), nullptr, nullptr, inst, nullptr
    );
    if (!hwnd) {
        UnregisterClassW(ClassName, inst);
        mRun = false;
        return;
    }
    mFont      = makeFont(16);
    mFontBold  = makeFont(18, true);
    mFontSmall = makeFont(13);
    mHwnd      = hwnd;
    SetTimer(hwnd, TimerId, 16, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    mHwnd = nullptr;
    DeleteObject(mFont);
    DeleteObject(mFontBold);
    DeleteObject(mFontSmall);
    UnregisterClassW(ClassName, inst);
}


static bool gameFocused(HWND self) {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    if (fg == self) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

void GuiWindow::onTimer() {
    HWND self = mHwnd.load();
    if (!self) return;
    auto& cfg    = mMod->getConfig();
    auto& player = mMod->getPlayer();

    // Hotkeys (edge-triggered, only while the game or this window has focus).
    auto edge = [&](int vk, bool& prev) {
        bool now = vk != 0 && mCapturingKey == 0 && gameFocused(self) && (GetAsyncKeyState(vk) & 0x8000) != 0;
        bool hit = now && !prev;
        prev     = now;
        return hit;
    };
    if (edge(cfg.openKey, mPrevOpenKey)) toggle();
    if (edge(cfg.pauseKey, mPrevPauseKey)) player.togglePause();
    if (edge(cfg.skipKey, mPrevSkipKey)) player.skip();
    if (edge(cfg.stopKey, mPrevStopKey)) player.stop();

    if (IsWindowVisible(self)) InvalidateRect(self, nullptr, FALSE);
}

bool GuiWindow::hover(RECT const& r) const { return mIn.mx >= r.left && mIn.mx < r.right && mIn.my >= r.top && mIn.my < r.bottom; }

std::string GuiWindow::clipboardText() {
    std::string out;
    if (!OpenClipboard(mHwnd.load())) return out;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (auto const* p = static_cast<wchar_t const*>(GlobalLock(h))) {
            out = audio::wideToUtf8(p);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    // single line, trimmed
    std::string t;
    for (char c : out)
        if (c != '\r' && c != '\n' && c != '\t' && c != ' ') t.push_back(c);
    return t;
}

bool GuiWindow::button(RECT r, std::wstring const& text, bool active, COLORREF accent) {
    ++mId;
    bool     h       = hover(r);
    bool     clicked = h && mIn.pressed;
    COLORREF base    = active ? (accent ? accent : cAccent) : (h ? cPanel2 : cPanel);
    if (h && mIn.down && !active) base = RGB(70, 75, 90);
    fillRound(mDc, r, base, 8);
    SelectObject(mDc, mFont);
    textIn(mDc, r, text, active ? RGB(255, 255, 255) : cText, DT_CENTER | DT_VCENTER);
    if (clicked) mIn.pressed = false;
    return clicked;
}

bool GuiWindow::toggleBox(RECT r, std::wstring const& text, bool on) {
    ++mId;
    bool h       = hover(r);
    bool clicked = h && mIn.pressed;
    RECT box     = rc(r.left, r.top + (rh(r) - 20) / 2, 20, 20);
    fillRound(mDc, box, on ? cAccent : (h ? cPanel2 : cPanel), 5);
    if (on) {
        HPEN    pen = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
        HGDIOBJ old = SelectObject(mDc, pen);
        MoveToEx(mDc, box.left + 5, box.top + 10, nullptr);
        LineTo(mDc, box.left + 9, box.top + 14);
        LineTo(mDc, box.left + 15, box.top + 6);
        SelectObject(mDc, old);
        DeleteObject(pen);
    }
    SelectObject(mDc, mFont);
    RECT t = r;
    t.left += 30;
    textIn(mDc, t, text, cText, DT_LEFT | DT_VCENTER);
    if (clicked) mIn.pressed = false;
    return clicked;
}

bool GuiWindow::slider(RECT r, float& v, float lo, float hi) {
    int  id      = ++mId;
    bool changed = false;
    if (hover(r) && mIn.pressed) {
        mDragId    = id;
        mIn.pressed = false;
    }
    if (mDragId == id) {
        if (mIn.down) {
            float t = (float)(mIn.mx - r.left) / (float)std::max(1, rw(r));
            t       = std::clamp(t, 0.0f, 1.0f);
            float nv = lo + t * (hi - lo);
            nv       = std::round(nv * 100.0f) / 100.0f; // 1 % steps
            if (nv != v) {
                v       = nv;
                changed = true;
            }
        }
        if (mIn.released || !mIn.down) mDragId = 0;
    }
    int  cy    = (r.top + r.bottom) / 2;
    RECT track = rc(r.left, cy - 3, rw(r), 6);
    fillRound(mDc, track, cPanel2, 6);
    float t    = std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f);
    int   kx   = r.left + (int)(t * rw(r));
    RECT  done = rc(r.left, cy - 3, std::max<int>(6, kx - r.left), 6);
    fillRound(mDc, done, cAccent, 6);
    RECT knob = rc(kx - 8, cy - 8, 16, 16);
    fillRound(mDc, knob, hover(r) || mDragId == id ? RGB(255, 255, 255) : RGB(215, 220, 230), 16);
    return changed;
}

void GuiWindow::label(int x, int y, std::wstring const& text, COLORREF c, bool smallFont) {
    SelectObject(mDc, smallFont ? mFontSmall : mFont);
    SetBkMode(mDc, TRANSPARENT);
    SetTextColor(mDc, c);
    TextOutW(mDc, x, y, text.c_str(), (int)text.size());
}

bool GuiWindow::textField(RECT r, std::string& value, std::wstring const& hint, bool /*password*/) {
    int  id      = ++mId;
    bool changed = false;
    if (mIn.pressed) {
        if (hover(r)) {
            mFocusId    = id;
            mIn.pressed = false;
        } else if (mFocusId == id) {
            mFocusId = 0;
        }
    }
    bool focused = mFocusId == id;
    fillRound(mDc, r, cPanel, 6);
    if (focused) {
        HPEN    pen = CreatePen(PS_SOLID, 1, cAccent);
        HGDIOBJ op  = SelectObject(mDc, pen);
        HGDIOBJ ob  = SelectObject(mDc, GetStockObject(NULL_BRUSH));
        RoundRect(mDc, r.left, r.top, r.right, r.bottom, 6, 6);
        SelectObject(mDc, op);
        SelectObject(mDc, ob);
        DeleteObject(pen);
        for (wchar_t c : mIn.typed) {
            value += audio::wideToUtf8(std::wstring(1, c));
            changed = true;
        }
        for (int k : mIn.keys) {
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (k == VK_BACK && !value.empty()) {
                // remove one UTF-8 code point
                size_t n = value.size() - 1;
                while (n > 0 && (static_cast<unsigned char>(value[n]) & 0xC0) == 0x80) --n;
                value.erase(n);
                changed = true;
            } else if (ctrl && k == 'V') {
                value += clipboardText();
                changed = true;
            } else if (k == VK_ESCAPE) {
                mFocusId = 0;
            } else if (k == VK_RETURN) {
                mSubmittedId = id;
            }
        }
    }
    SelectObject(mDc, mFont);
    RECT t = r;
    t.left += 10;
    t.right -= 10;
    if (value.empty()) {
        textIn(mDc, t, hint, cDim, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
    } else {
        std::wstring w = widen(value);
        // Left-aligned like a normal text box; only when the text overflows the field while it
        // is being edited, show the tail (where the caret is) instead of the head.
        SIZE         sz{};
        GetTextExtentPoint32W(mDc, w.c_str(), (int)w.size(), &sz);
        bool const overflow = sz.cx > (t.right - t.left);
        textIn(mDc, t, w, cText, DT_LEFT | DT_VCENTER | (focused && overflow ? DT_RIGHT : DT_END_ELLIPSIS));
    }
    return changed;
}


static std::wstring clock(int64_t ms) {
    if (ms < 0) ms = 0;
    int64_t s = ms / 1000;
    wchar_t b[32];
    if (s >= 3600) swprintf(b, 32, L"%lld:%02lld:%02lld", (long long)(s / 3600), (long long)(s / 60 % 60), (long long)(s % 60));
    else swprintf(b, 32, L"%lld:%02lld", (long long)(s / 60), (long long)(s % 60));
    return b;
}

void GuiWindow::refreshDevices() {
    mOutputs       = audio::listAudioDevices(eRender);
    mDevicesLoaded = true;
}

void GuiWindow::runSearch() {
    std::string q = mSearchText;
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

void GuiWindow::render(HDC dc, int w, int h) {
    mDc = dc;
    mId = 0;
    if (!mDevicesLoaded) refreshDevices();

    RECT all{0, 0, w, h};
    fill(dc, all, cBg);
    SelectObject(dc, mFont);

    wchar_t const* names[4] = {L"Now Playing", L"Queue", L"Search", L"Settings"};
    int            tw       = (w - 40) / 4;
    {
        auto snap = mMod->getPlayer().snapshot();
        std::wstring qLabel = L"Queue (" + std::to_wstring(snap.queue.size()) + L")";
        for (int i = 0; i < 4; ++i)
            if (button(rc(20 + i * tw, 12, tw - 6, 34), i == 1 ? qLabel : std::wstring(names[i]), mTab == i)) mTab = (Tab)i;
    }

    switch (mTab) {
    case TabNow: drawNowTab(dc, w, h); break;
    case TabQueue: drawQueueTab(dc, w, h); break;
    case TabSearch: drawSearchTab(dc, w, h); break;
    case TabSettings: drawSettingsTab(dc, w, h); break;
    }

    mIn.pressed  = false;
    mIn.released = false;
    mIn.wheel    = 0;
    mIn.typed.clear();
    mIn.keys.clear();
    mSubmittedId = 0;
    mDc          = nullptr;
}

void GuiWindow::drawTrackRow(HDC dc, RECT row, yt::TrackInfo const& t, std::wstring const& prefix) {
    fillRound(dc, row, cPanel, 8);
    int  textRight = row.right; // callers shrink the text area by drawing buttons over the right side
    RECT tr        = rc(row.left + 12, row.top + 6, rw(row) - 24, 22);
    SelectObject(dc, mFont);
    textIn(dc, tr, prefix + widen(t.title), cText, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
    std::wstring sub = widen(t.author);
    if (t.durationMs > 0) sub += (sub.empty() ? L"" : L"  -  ") + clock(t.durationMs);
    SelectObject(dc, mFontSmall);
    textIn(dc, rc(row.left + 12, row.top + 30, rw(row) - 24, 18), sub, cDim, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
    (void)textRight;
}

void GuiWindow::drawNowTab(HDC dc, int w, int /*h*/) {
    auto& player = mMod->getPlayer();
    auto  s      = player.snapshot();
    int   x      = 20;
    int   cw     = w - 40;
    int   y      = 62;

    // ---- now playing card
    RECT card = rc(x, y, cw, 96);
    fillRound(dc, card, cPanel, 10);
    SelectObject(dc, mFontBold);
    std::wstring title = s.hasCurrent ? widen(s.current.title) : L"Nothing playing";
    textIn(dc, rc(x + 16, y + 10, cw - 32, 26), title, cText, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
    SelectObject(dc, mFont);
    textIn(dc, rc(x + 16, y + 38, cw - 32, 20), s.hasCurrent ? widen(s.current.author) : L"Paste a YouTube link or type a search below", cDim, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
    std::wstring status;
    COLORREF     sc = cDim;
    if (!s.error.empty()) {
        status = widen(s.error);
        sc     = cYellow;
    } else if (s.state == player::State::Loading) {
        status = widen(s.status.empty() ? "Loading..." : s.status);
    } else if (s.state == player::State::Paused) {
        status = L"Paused";
    } else if (s.state == player::State::Playing) {
        status = L"Playing";
        sc     = cGreen;
    }
    if (!s.outputRunning) {
        status = L"Audio output is not running - check the device in Settings";
        sc     = cRed;
    }
    textIn(dc, rc(x + 16, y + 64, cw - 32, 22), status, sc, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
    y += 112;

    // ---- input
    int  inputId = mId + 1;
    bool changed = false;
    textField(rc(x, y, cw - 176, 36), mInputText, L"YouTube URL, video ID or search term");
    (void)changed;
    bool submit = mSubmittedId == inputId;
    if (button(rc(x + cw - 168, y, 80, 36), L"Play", true, cGreen) || submit) {
        if (!mInputText.empty()) {
            player.play(mInputText);
            mInputText.clear();
            mFocusId = 0;
        }
    }
    if (button(rc(x + cw - 82, y, 82, 36), L"Queue")) {
        if (!mInputText.empty()) {
            player.enqueue(mInputText);
            mInputText.clear();
        }
    }
    y += 52;

    // ---- scrubber
    bool  seekable = (s.state == player::State::Playing || s.state == player::State::Paused) && s.lengthMs > 0;
    float lengthF  = (float)std::max<int64_t>(1, s.lengthMs);
    float posF     = mScrubbing ? mScrubValue : (float)s.positionMs;
    label(x, y, clock((int64_t)posF), cText);
    label(x + cw - 60, y, seekable || s.lengthMs > 0 ? clock(s.lengthMs) : L"--:--", cDim);
    y += 24;
    {
        RECT sr = rc(x, y, cw, 24);
        if (seekable) {
            float v = posF;
            if (slider(sr, v, 0.0f, lengthF)) {
                mScrubbing  = true;
                mScrubValue = v;
            }
            if (mScrubbing && !mIn.down) {
                player.seek((int64_t)mScrubValue);
                mScrubbing = false;
            }
        } else {
            float zero = 0.0f;
            slider(sr, zero, 0.0f, 1.0f);
            mScrubbing = false;
        }
    }
    y += 40;

    // ---- transport
    int bw = (cw - 4 * 8) / 5;
    int bx = x;
    if (button(rc(bx, y, bw, 40), L"-10s")) player.seekRelative(-10000);
    bx += bw + 8;
    bool paused = s.state == player::State::Paused;
    if (button(rc(bx, y, bw, 40), paused ? L"Resume" : L"Pause", true)) player.togglePause();
    bx += bw + 8;
    if (button(rc(bx, y, bw, 40), L"+10s")) player.seekRelative(10000);
    bx += bw + 8;
    if (button(rc(bx, y, bw, 40), L"Skip")) player.skip();
    bx += bw + 8;
    if (button(rc(bx, y, bw, 40), L"Stop", false, cRed)) player.stop();
    y += 60;

    // ---- speed + volume
    wchar_t buf[48];
    swprintf(buf, 48, L"Speed  %.2fx", s.speed);
    label(x, y, buf, cText);
    if (button(rc(x + cw - 60, y - 4, 60, 28), L"1.0x")) player.setSpeed(1.0f);
    y += 28;
    {
        float v = s.speed;
        if (slider(rc(x, y, cw, 24), v, 0.5f, 2.0f)) {
            v = std::round(v * 20.0f) / 20.0f; // 0.05 steps
            player.setSpeed(v);
        }
        if (!mIn.down && mIn.released) mMod->saveConfig();
    }
    y += 40;
    swprintf(buf, 48, L"Volume  %d%%", s.volume);
    label(x, y, buf, cText);
    y += 28;
    {
        float v = (float)s.volume;
        if (slider(rc(x, y, cw, 24), v, 0.0f, 200.0f)) player.setVolume((int)std::lround(v));
        if (!mIn.down && mIn.released) mMod->saveConfig();
    }
}

void GuiWindow::drawQueueTab(HDC dc, int w, int h) {
    auto& player = mMod->getPlayer();
    auto  s      = player.snapshot();
    int   x      = 20;
    int   cw     = w - 40;
    int   y      = 62;

    label(x, y + 6, L"Up next", cDim, true);
    if (button(rc(x + cw - 130, y, 130, 30), L"Clear queue", false, cRed) && !s.queue.empty()) player.clearQueue();
    y += 40;
    RECT area = rc(x, y, cw, h - y - 16);
    if (s.queue.empty()) {
        label(x, y + 8, L"The queue is empty. Use Queue on the Now Playing or Search tab.", cDim);
        return;
    }
    int rowH     = 58;
    int contentH = (int)s.queue.size() * rowH;
    if (hover(area) && mIn.wheel != 0) mQueueScroll -= (float)mIn.wheel / 120.0f * 52.0f;
    mQueueScroll = std::clamp(mQueueScroll, 0.0f, (float)std::max(0, contentH - rh(area)));

    SaveDC(dc);
    IntersectClipRect(dc, area.left, area.top, area.right, area.bottom);
    int ry = area.top - (int)mQueueScroll;
    int pendingMoveFrom = -1, pendingMoveTo = -1, pendingPlay = -1, pendingRemove = -1;
    for (size_t i = 0; i < s.queue.size(); ++i) {
        RECT row = rc(x, ry, cw - 8, rowH - 6);
        if (row.bottom >= area.top && row.top <= area.bottom) {
            drawTrackRow(dc, rc(row.left, row.top, rw(row) - 188, rh(row)), s.queue[i], std::to_wstring(i + 1) + L".  ");
            int bx = row.right - 180;
            int by = row.top + (rh(row) - 32) / 2;
            if (button(rc(bx, by, 32, 32), L"^") && i > 0) { pendingMoveFrom = (int)i; pendingMoveTo = (int)i - 1; }
            if (button(rc(bx + 36, by, 32, 32), L"v") && i + 1 < s.queue.size()) { pendingMoveFrom = (int)i; pendingMoveTo = (int)i + 1; }
            if (button(rc(bx + 72, by, 56, 32), L"Play", true)) pendingPlay = (int)i;
            if (button(rc(bx + 132, by, 48, 32), L"Del", false, cRed)) pendingRemove = (int)i;
        } else {
            mId += 4; // keep widget ids stable for off-screen rows
        }
        ry += rowH;
    }
    RestoreDC(dc, -1);
    if (pendingMoveFrom >= 0) player.moveQueueItem((size_t)pendingMoveFrom, (size_t)pendingMoveTo);
    else if (pendingPlay >= 0) player.playQueueItem((size_t)pendingPlay);
    else if (pendingRemove >= 0) player.removeQueueItem((size_t)pendingRemove);
}

void GuiWindow::drawSearchTab(HDC dc, int w, int h) {
    auto& player = mMod->getPlayer();
    int   x      = 20;
    int   cw     = w - 40;
    int   y      = 62;

    int  fieldId = mId + 1;
    textField(rc(x, y, cw - 100, 36), mSearchText, L"Search YouTube");
    bool submit = mSubmittedId == fieldId;
    if (button(rc(x + cw - 92, y, 92, 36), mSearching.load() ? L"..." : L"Search", true) || submit) runSearch();
    y += 48;

    std::vector<yt::TrackInfo> results;
    std::string                status;
    {
        std::lock_guard<std::mutex> l(mSearchMutex);
        results = mResults;
        status  = mSearchStatus;
    }
    if (!status.empty()) {
        label(x, y, widen(status), status == "Searching..." ? cDim : cYellow, true);
        y += 22;
    }
    RECT area = rc(x, y, cw, h - y - 16);
    if (results.empty()) return;

    int rowH     = 58;
    int contentH = (int)results.size() * rowH;
    if (hover(area) && mIn.wheel != 0) mSearchScroll -= (float)mIn.wheel / 120.0f * 52.0f;
    mSearchScroll = std::clamp(mSearchScroll, 0.0f, (float)std::max(0, contentH - rh(area)));

    SaveDC(dc);
    IntersectClipRect(dc, area.left, area.top, area.right, area.bottom);
    int ry = area.top - (int)mSearchScroll;
    int playIdx = -1, queueIdx = -1;
    for (size_t i = 0; i < results.size(); ++i) {
        RECT row = rc(x, ry, cw - 8, rowH - 6);
        if (row.bottom >= area.top && row.top <= area.bottom) {
            drawTrackRow(dc, rc(row.left, row.top, rw(row) - 144, rh(row)), results[i], L"");
            int bx = row.right - 136;
            int by = row.top + (rh(row) - 32) / 2;
            if (button(rc(bx, by, 62, 32), L"Play", true)) playIdx = (int)i;
            if (button(rc(bx + 68, by, 68, 32), L"Queue")) queueIdx = (int)i;
        } else {
            mId += 2;
        }
        ry += rowH;
    }
    RestoreDC(dc, -1);
    if (playIdx >= 0) player.playTrackNow(results[(size_t)playIdx]);
    if (queueIdx >= 0) player.enqueueTrack(results[(size_t)queueIdx]);
}

void GuiWindow::drawSettingsTab(HDC dc, int w, int /*h*/) {
    auto& cfg    = mMod->getConfig();
    auto& player = mMod->getPlayer();
    int   x      = 20;
    int   cw     = w - 40;
    int   y      = 62;

    // ---- playback
    label(x, y, L"Playback", cDim, true);
    y += 24;
    if (toggleBox(rc(x, y, cw, 28), L"Play the next queued track automatically", cfg.autoAdvance)) {
        cfg.autoAdvance = !cfg.autoAdvance;
        mMod->saveConfig();
    }
    y += 40;
    {
        wchar_t b[64];
        swprintf(b, 64, L"Buffer  %d s", cfg.bufferSeconds);
        label(x, y, b, cText);
        y += 26;
        float v = (float)cfg.bufferSeconds;
        if (slider(rc(x, y, cw, 24), v, 1.0f, 10.0f)) cfg.bufferSeconds = (int)std::lround(v);
        if (!mIn.down && mIn.released) mMod->saveConfig();
        y += 40;
    }

    // ---- output device
    label(x, y, L"Output device", cDim, true);
    y += 22;
    {
        int idx = 0;
        for (size_t i = 0; i < mOutputs.size(); ++i)
            if (audio::wideToUtf8(mOutputs[i].id) == cfg.outputDevice) idx = (int)i + 1;
        std::wstring name = idx == 0 ? L"System default" : widen(mOutputs[(size_t)idx - 1].name);
        int          n    = (int)mOutputs.size() + 1;
        bool         changed = false;
        if (button(rc(x, y, 40, 36), L"<")) {
            idx     = (idx + n - 1) % n;
            changed = true;
        }
        RECT nr = rc(x + 48, y, cw - 96, 36);
        fillRound(dc, nr, cPanel, 8);
        SelectObject(dc, mFont);
        textIn(dc, rc(nr.left + 10, nr.top, rw(nr) - 20, rh(nr)), name, cText, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);
        if (button(rc(x + cw - 40, y, 40, 36), L">")) {
            idx     = (idx + 1) % n;
            changed = true;
        }
        if (changed) {
            cfg.outputDevice = idx == 0 ? std::string() : audio::wideToUtf8(mOutputs[(size_t)idx - 1].id);
            mMod->saveConfig();
            player.restartOutput();
        }
        y += 46;
        if (button(rc(x, y, 140, 30), L"Refresh devices")) refreshDevices();
        y += 44;
    }

    // ---- yt-dlp fallback
    label(x, y, L"Optional yt-dlp fallback (only used if the built-in resolver fails)", cDim, true);
    y += 22;
    if (textField(rc(x, y, cw, 36), cfg.ytdlpPath, L"Path to yt-dlp.exe (leave empty to never use it)")) mMod->saveConfig();
    y += 52;

    // ---- hotkeys
    label(x, y, L"Hotkeys (click, then press a key; Esc cancels, Backspace clears)", cDim, true);
    y += 24;
    struct Row { wchar_t const* name; int* key; int id; };
    Row rows[4] = {{L"Open this window", &cfg.openKey, 1}, {L"Pause / resume", &cfg.pauseKey, 2}, {L"Next track", &cfg.skipKey, 3}, {L"Stop", &cfg.stopKey, 4}};
    for (auto& r : rows) {
        label(x, y + 8, r.name, cText);
        bool capturing = mCapturingKey == r.id;
        std::wstring kt = capturing ? L"Press a key..." : vkName(*r.key);
        if (button(rc(x + cw - 200, y, 200, 34), kt, capturing)) mCapturingKey = capturing ? 0 : r.id;
        if (capturing) {
            for (int k : mIn.keys) {
                if (k == VK_ESCAPE) {
                    mCapturingKey = 0;
                } else if (k == VK_BACK) {
                    *r.key        = 0;
                    mCapturingKey = 0;
                    mMod->saveConfig();
                } else if (k != VK_CONTROL && k != VK_SHIFT && k != VK_MENU) {
                    *r.key        = k;
                    mCapturingKey = 0;
                    mMod->saveConfig();
                }
                break;
            }
        }
        y += 42;
    }
}

} // namespace levi_music::ui
