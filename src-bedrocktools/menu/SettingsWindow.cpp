#include "menu/SettingsWindow.hpp"
#include "core/ModuleRegistry.hpp"
#include "entry/BedrockToolsMod.hpp"
#include "modules/HudModules.hpp"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <thread>

namespace bedrock_tools {
namespace {

constexpr wchar_t ClassName[] = L"BedrockToolsSettings";
constexpr int     TimerId     = 1;

constexpr COLORREF cBg     = RGB(24, 26, 33);
constexpr COLORREF cPanel  = RGB(33, 36, 45);
constexpr COLORREF cPanel2 = RGB(48, 52, 64);
constexpr COLORREF cAccent = RGB(64, 148, 226);
constexpr COLORREF cText   = RGB(238, 241, 246);
constexpr COLORREF cDim    = RGB(150, 157, 170);
constexpr COLORREF cGreen  = RGB(78, 190, 110);

std::wstring widen(std::string const& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

char const* keyName(int vk) {
    static char buf[32];
    if (vk == 0) return "(none)";
    UINT scan = MapVirtualKeyA((UINT)vk, MAPVK_VK_TO_VSC);
    if (GetKeyNameTextA((LONG)(scan << 16), buf, sizeof(buf)) > 0) return buf;
    return "?";
}

// Same focus check as the Levi Music window: the game process (or this window) has focus.
bool gameFocused(HWND self) {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    if (fg == self) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

} // namespace

RECT SettingsWindow::rc(float x, float y, float w, float h) {
    RECT r{};
    r.left   = (LONG)x;
    r.top    = (LONG)y;
    r.right  = (LONG)(x + w);
    r.bottom = (LONG)(y + h);
    return r;
}

HFONT SettingsWindow::fontFor(bool bold, int h) const { return CreateFontW(-h, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI"); }

void SettingsWindow::label(int x, int y, std::wstring const& text, COLORREF c, bool smallFont) {
    SelectObject(mDc, smallFont ? mFontSmall : mFont);
    SetBkMode(mDc, TRANSPARENT);
    SetTextColor(mDc, c);
    RECT  r    = rc(float(x), float(y), 4000, 30);
    RECT  clip = r;
    DrawTextW(mDc, text.c_str(), (int)text.size(), &clip, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    DrawTextW(mDc, text.c_str(), (int)text.size(), &r, DT_LEFT | DT_NOPREFIX);
}

bool SettingsWindow::button(RECT r, std::wstring const& text, bool active) {
    POINT p = mMouse;
    bool const h = PtInRect(&r, p) != 0;
    bool const click = h && mIn.pressed;
    COLORREF base = active ? cAccent : (h ? cPanel2 : cPanel);
    HBRUSH  br = CreateSolidBrush(base);
    FillRect(mDc, &r, br);
    DeleteObject(br);
    // border
    HGDIOBJ ob = SelectObject(mDc, GetStockObject(BLACK_PEN));
    FrameRect(mDc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
    SelectObject(mDc, ob);
    SelectObject(mDc, mFont);
    SetBkMode(mDc, TRANSPARENT);
    SetTextColor(mDc, cText);
    DrawTextW(mDc, text.c_str(), (int)text.size(), &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if (click) mIn.pressed = false;
    return click;
}

bool SettingsWindow::checkbox(RECT r, std::wstring const& text, bool on) {
    RECT box = r;
    box.right = box.left + 20;
    COLORREF fill = on ? cGreen : cPanel2;
    HBRUSH   br   = CreateSolidBrush(fill);
    FillRect(mDc, &box, br);
    DeleteObject(br);
    FrameRect(mDc, &box, (HBRUSH)GetStockObject(BLACK_BRUSH));
    if (on) {
        SelectObject(mDc, mFontBold);
        SetBkMode(mDc, TRANSPARENT);
        SetTextColor(mDc, RGB(12, 14, 16));
        DrawTextW(mDc, L"x", 1, &box, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    RECT t = r;
    t.left += 28;
    SelectObject(mDc, mFont);
    SetBkMode(mDc, TRANSPARENT);
    SetTextColor(mDc, cText);
    DrawTextW(mDc, text.c_str(), (int)text.size(), &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    bool const click = PtInRect(&r, mMouse) && mIn.pressed;
    if (click) mIn.pressed = false;
    return click;
}

// ---- window skeleton (same proven pattern as the Levi Music window) --------------------------------

LRESULT CALLBACK SettingsWindow::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) {
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return self->handle(hwnd, msg, wp, lp);
}

LRESULT SettingsWindow::handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TIMER:
        pollKeys(hwnd); // hotkeys + module keybinds, polled like the Levi Music window
        InvalidateRect(hwnd, nullptr, TRUE); // hover states change every frame
        return 0;
    case WM_MOUSEWHEEL: mIn.wheel += GET_WHEEL_DELTA_WPARAM(wp); return 0;
    case WM_CHAR:
        if (wp >= 32 && wp != 127) mIn.typed.push_back((wchar_t)wp);
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: mIn.keys.push_back((int)wp); return 0;
    case WM_CLOSE:
        if (BedrockToolsMod::getInstance().running()) {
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
        int const w = r.right - r.left, h = r.bottom - r.top;
        HDC     mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
        HGDIOBJ old = SelectObject(mem, bmp);
        mPressed = (GetKeyState(VK_LBUTTON) & 0x8000) != 0;
        mIn.pressed = mPressed && !mPrevDown; // click edge, not hold
        mPrevDown   = mPressed;
        GetCursorPos(&mMouse);
        ScreenToClient(hwnd, &mMouse);
        render(mem, w, h);
        BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        // consume per-frame input
        mIn.pressed = false;
        mIn.typed.clear();
        mIn.keys.clear();
        mIn.wheel   = 0;
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    default: break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void SettingsWindow::threadMain() {
    HINSTANCE   inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = &SettingsWindow::wndProc;
    wc.hInstance     = inst;
    wc.lpszClassName = ClassName;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_THICKFRAME;
    RECT  want  = {0, 0, 520, 620};
    AdjustWindowRect(&want, style, FALSE);
    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST, ClassName, L"BedrockTools", style, CW_USEDEFAULT, CW_USEDEFAULT, want.right - want.left,
        want.bottom - want.top, nullptr, nullptr, inst, this
    );
    if (!hwnd) {
        UnregisterClassW(ClassName, inst);
        return;
    }
    mFont      = fontFor(false, 16);
    mFontBold  = fontFor(true, 16);
    mFontSmall = fontFor(false, 13);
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

// ---- key polling (proven mechanism: GetAsyncKeyState edges on the UI thread) ------------------------

void SettingsWindow::pollKeys(HWND self) {
    bool const focused = gameFocused(self);
    bool const menuDown = focused && (GetAsyncKeyState(mMenuKey.load()) & 0x8000) != 0;
    if (menuDown && !mPrevMenuKey) {
        if (IsWindowVisible(self)) {
            ShowWindow(self, SW_HIDE);
        } else {
            ShowWindow(self, SW_RESTORE);
            SetForegroundWindow(self);
        }
    }
    mPrevMenuKey = menuDown;

    // module toggle keybinds (edge-triggered, game focused, not while capturing a key)
    auto& mods = ModuleRegistry::get().modules();
    for (auto const& m : mods) {
        int const vk = m->keybind;
        if (vk <= 0 || vk >= 256 || mCaptureId != 0) {
            if (vk > 0 && vk < 256) mPrevModuleKey[vk] = false;
            continue;
        }
        bool const down  = focused && (GetAsyncKeyState(vk) & 0x8000) != 0;
        bool const edge  = down && !mPrevModuleKey[vk];
        mPrevModuleKey[vk] = down;
        if (edge) ModuleRegistry::get().onKey(vk, true);
    }

    // keystrokes module: track movement keys directly
    if (auto* mod = ModuleRegistry::get().find("bedrocktools.Keystrokes")) {
        auto* k            = static_cast<KeystrokesModule*>(mod);
        bool const inWorld = focused;
        k->w.store(inWorld && (GetAsyncKeyState('W') & 0x8000) != 0);
        k->a.store(inWorld && (GetAsyncKeyState('A') & 0x8000) != 0);
        k->s.store(inWorld && (GetAsyncKeyState('S') & 0x8000) != 0);
        k->d.store(inWorld && (GetAsyncKeyState('D') & 0x8000) != 0);
        k->space.store(inWorld && (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0);
        k->shift.store(inWorld && (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
    }
}

// ---- render ----------------------------------------------------------------------------------------

void SettingsWindow::render(HDC dc, int w, int h) {
    mDc = dc;
    RECT all{0, 0, w, h};
    HBRUSH bg = CreateSolidBrush(cBg);
    FillRect(dc, &all, bg);
    DeleteObject(bg);
    SelectObject(dc, mFont);

    SetBkMode(mDc, TRANSPARENT);

    label(16, 14, L"BedrockTools - modules", cText, true);
    label(16, 40, L"Tick a module to enable it. \"Bind\" captures a toggle key, \"Corner\" moves the HUD block.", cDim);

    // scroll area
    RECT list = rc(10, 66, float(w) - 20.f, float(h) - 76.f);
    HBRUSH lb = CreateSolidBrush(cPanel);
    FillRect(mDc, &list, lb);
    DeleteObject(lb);

    float const rowH   = 54.f;
    auto const& mods   = ModuleRegistry::get().modules();
    float const content = float(mods.size()) * rowH + 8.f;
    float const viewH  = rh(list);
    float       maxScroll = std::max(0.f, content - viewH);
    mScroll       = std::clamp(mScroll - mIn.wheel * 0.5f, 0.f, maxScroll);

    SetBkMode(mDc, TRANSPARENT);
    for (size_t i = 0; i < mods.size(); ++i) {
        Module& m = *mods[i];
        float   y = list.top + 8.f + float(i) * rowH - mScroll;
        if (y + rowH < list.top || y > list.bottom) continue;

        // enable checkbox + name
        RECT row = rc(list.left + 8.f, y, rw(list) - 16.f, rowH - 6.f);
        bool toggle = checkbox(rc(row.left + 4, y + 6, 220, 22), widen(m.name), m.masterEnabled);
        if (toggle) {
            m.setMasterEnabled(!m.masterEnabled);
            BedrockToolsMod::getInstance().saveConfigNow();
        }

        label(int(row.left + 12), int(y + 30), widen(m.description), cDim, true);

        // keybind button
        int  bindId = int(100000 + i);
        RECT bindR  = rc(row.right - 150, y + 4, 70, 22);
        bool bindHit = PtInRect(&bindR, mMouse) && mIn.pressed;
        if (mCaptureId == bindId) {
            HBRUSH ab = CreateSolidBrush(cAccent);
            FillRect(mDc, &bindR, ab);
            DeleteObject(ab);
            SetBkMode(mDc, TRANSPARENT);
            SetTextColor(mDc, cText);
            SelectObject(mDc, mFont);
            DrawTextW(mDc, L"press...", 8, &bindR, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else {
            std::wstring label2 = L"Bind: " + widen(keyName(m.keybind));
            SelectObject(mDc, mFont);
            SetBkMode(mDc, TRANSPARENT);
            RECT    bb = bindR;
            HBRUSH  b2 = CreateSolidBrush(PtInRect(&bindR, mMouse) ? cPanel2 : cPanel);
            FillRect(mDc, &bb, b2);
            DeleteObject(b2);
            FrameRect(mDc, &bb, (HBRUSH)GetStockObject(BLACK_BRUSH));
            SetTextColor(mDc, cText);
            DrawTextW(mDc, label2.c_str(), (int)label2.size(), &bb, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        if (bindHit) {
            mIn.pressed = false;
            mCaptureId  = (mCaptureId == bindId) ? 0 : bindId;
        }
        // keybind capture applies on any key down while capturing
        if (mCaptureId == bindId) {
            for (int k : mIn.keys) {
                if (k == VK_ESCAPE) {
                    mCaptureId = 0;
                } else {
                    m.keybind  = k;
                    mCaptureId = 0;
                    BedrockToolsMod::getInstance().saveConfigNow();
                }
                break;
            }
        }

        // corner cycle (HUD modules only)
        static wchar_t const* cornerNames[4] = {L"TL", L"TR", L"BL", L"BR"};
        RECT cr = rc(row.right - 70, y + 4, 60, 22);
        bool cornerHit = PtInRect(&cr, mMouse) && mIn.pressed;
        HBRUSH  cb = CreateSolidBrush(PtInRect(&cr, mMouse) ? cPanel2 : cPanel);
        FillRect(mDc, &cr, cb);
        DeleteObject(cb);
        FrameRect(mDc, &cr, (HBRUSH)GetStockObject(BLACK_BRUSH));
        SetBkMode(mDc, TRANSPARENT);
        SetTextColor(mDc, cText);
        SelectObject(mDc, mFont);
        DrawTextW(mDc, cornerNames[m.corner & 3], 2, &cr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (cornerHit) {
            mIn.pressed = false;
            m.corner    = (m.corner + 1) & 3;
            BedrockToolsMod::getInstance().saveConfigNow();
        }
    }

    mDc = nullptr;
}

// ---- lifecycle ----------------------------------------------------------------------------------------

void SettingsWindow::start() {
    std::thread([this] { threadMain(); }).detach();
}

void SettingsWindow::stop() {
    HWND hwnd = mHwnd;
    if (hwnd) PostMessageW(hwnd, WM_CLOSE, 0, 0);
}

} // namespace bedrock_tools
