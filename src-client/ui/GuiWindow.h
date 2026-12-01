#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <windows.h>

#include "audio/WasapiCommon.h"
#include "yt/YouTube.h"

namespace levi_music {
class MusicMod;
}

namespace levi_music::ui {

// Custom-drawn dark window with four tabs (Now Playing, Queue, Search, Settings), the same
// layout as the Soundboard mod's YouTube Music screen. Opens with the configured hotkey (F8).
class GuiWindow {
public:
    ~GuiWindow() { stop(); }

    void start(MusicMod* mod);
    void stop();
    void toggle();

private:
    struct Input {
        int              mx = 0, my = 0;
        bool             down = false, pressed = false, released = false;
        int              wheel = 0;
        std::wstring     typed;
        std::vector<int> keys; // WM_KEYDOWN codes this frame
    };
    enum Tab { TabNow = 0, TabQueue = 1, TabSearch = 2, TabSettings = 3 };

    static LRESULT CALLBACK wndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT                 handle(HWND, UINT, WPARAM, LPARAM);
    void                    threadMain();
    void                    onTimer();
    void                    render(HDC dc, int w, int h);

    // immediate-mode widgets
    bool        button(RECT r, std::wstring const& text, bool active = false, COLORREF accent = 0);
    bool        slider(RECT r, float& v, float lo, float hi);
    bool        toggleBox(RECT r, std::wstring const& text, bool on);
    void        label(int x, int y, std::wstring const& text, COLORREF c, bool smallFont = false);
    bool        textField(RECT r, std::string& value, std::wstring const& hint, bool password = false);
    bool        hover(RECT const& r) const;
    std::string clipboardText();

    void drawNowTab(HDC dc, int w, int h);
    void drawQueueTab(HDC dc, int w, int h);
    void drawSearchTab(HDC dc, int w, int h);
    void drawSettingsTab(HDC dc, int w, int h);
    void drawTrackRow(HDC dc, RECT row, yt::TrackInfo const& t, std::wstring const& prefix);
    void runSearch();
    void refreshDevices();

    MusicMod*         mMod = nullptr;
    HDC               mDc  = nullptr; // valid only inside render()
    std::thread       mThread;
    std::atomic<HWND> mHwnd{nullptr};
    std::atomic<bool> mRun{false};

    // UI state (GUI thread only unless noted)
    Input   mIn;
    int     mId = 0, mDragId = 0, mFocusId = 0, mSubmittedId = 0;
    Tab     mTab = TabNow;
    HFONT   mFont = nullptr, mFontBold = nullptr, mFontSmall = nullptr;
    bool    mPrevOpenKey = false, mPrevPauseKey = false, mPrevSkipKey = false, mPrevStopKey = false;
    int     mCapturingKey = 0; // 0 none, 1 open, 2 pause, 3 skip, 4 stop
    float   mQueueScroll = 0.0f, mSearchScroll = 0.0f;

    std::string mInputText;  // URL / search box on the Now Playing tab
    std::string mSearchText; // search tab box
    bool        mScrubbing = false;
    float       mScrubValue = 0.0f;

    std::vector<audio::AudioDeviceInfo> mOutputs;
    bool                                mDevicesLoaded = false;

    std::mutex                 mSearchMutex;
    std::vector<yt::TrackInfo> mResults;
    std::string                mSearchStatus;
    std::atomic<bool>          mSearching{false};
};

} // namespace levi_music::ui
