#pragma once

// PC settings window for BedrockTools (replaces LeviLauncher's Android mod menu). Same
// immediate-mode WinGUI skeleton as the Levi Music window: a dedicated UI thread, a 16 ms
// timer-driven render, checkboxes and keybind capture.

#include <string>
#include <vector>
#include <mutex>
#include <atomic>

#include <windows.h>

namespace bedrock_tools {

class SettingsWindow {
public:
    void start();
    void stop();
    // Menu open/close key (Windows VK code); polled on the UI thread, same mechanism as the
    // Levi Music window (LL KeyInputEvent does not fire during gameplay).
    void setMenuKey(int vk) { mMenuKey.store(vk); }

private:
    static LRESULT CALLBACK wndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT                 handle(HWND, UINT, WPARAM, LPARAM);
    void                    threadMain();
    void                    render(HDC dc, int w, int h);
    void                    pollKeys(HWND self);

    struct Widget {
        RECT r;
        int  id = 0;
        bool hovered = false;
    };

    bool button(RECT r, std::wstring const& text, bool active = false);
    bool checkbox(RECT r, std::wstring const& text, bool on);
    void label(int x, int y, std::wstring const& text, COLORREF c, bool smallFont = false);

    static RECT     rc(float x, float y, float w, float h);
    static float    rw(RECT r) { return float(r.right - r.left); }
    static float    rh(RECT r) { return float(r.bottom - r.top); }

    HFONT fontFor(bool bold, int h) const;

    // input state (UI thread only)
    HWND mHwnd = nullptr;
    HDC  mDc   = nullptr;
    bool mPressed  = false;
    bool mPrevDown = false;
    std::atomic<int> mMenuKey{0x76}; // VK_F7
    bool mPrevMenuKey = false;
    bool mPrevModuleKey[256] = {};
    POINT mMouse{};
    float mScroll    = 0.f;
    int   mCaptureId = 0; // module keybind capture in progress
    HFONT mFont = nullptr, mFontBold = nullptr, mFontSmall = nullptr;

    struct Input {
        bool        pressed = false, released = false;
        std::wstring typed;
        std::vector<int> keys;
        float wheel = 0.f;
    };
    Input mIn;
};

} // namespace bedrock_tools
