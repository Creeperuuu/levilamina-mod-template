#pragma once

#include <windows.h>

namespace levi_voicechat::ui {

// Finds the game's main window: the largest visible, unowned top-level window of this process,
// ignoring the mod's own overlay/GUI windows (window class names starting with "LeviVoiceChat").
HWND findGameWindow();

// True while the foreground window belongs to this (the game) process.
bool processIsForeground();

} // namespace levi_voicechat::ui
