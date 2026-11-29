#include "ui/GameWindow.h"

#include <cwchar>

namespace levi_voicechat::ui {

HWND findGameWindow() {
    struct Ctx {
        HWND  best     = nullptr;
        long  bestArea = 0;
        DWORD pid      = 0;
    } ctx;
    ctx.pid = GetCurrentProcessId();
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(lp);
            if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            if (pid != c->pid) return TRUE;
            wchar_t cls[64] = {};
            GetClassNameW(h, cls, 64);
            if (wcsncmp(cls, L"LeviVoiceChat", 13) == 0) return TRUE;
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

bool processIsForeground() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

} // namespace levi_voicechat::ui
