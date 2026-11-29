#pragma once

#include <string>

#include <windows.h>

namespace levi_voicechat::ui {

// Plain GDI vector icons. All draw into a square of side `s` at (x, y).
void drawMicIcon(HDC dc, int x, int y, int s, COLORREF color, bool slashed);
void drawSpeakerIcon(HDC dc, int x, int y, int s, COLORREF color, bool slashed);
void drawWarningIcon(HDC dc, int x, int y, int s, COLORREF color);
void drawGroupIcon(HDC dc, int x, int y, int s, COLORREF color);
void drawSoundWaveIcon(HDC dc, int x, int y, int s, COLORREF color); // "speaking" indicator

// Text with a dark outline so it stays readable over any game scene. Uses the DC's current font.
void drawOutlinedText(HDC dc, std::wstring const& text, int x, int y, COLORREF color, COLORREF outline = RGB(0, 0, 0));

HFONT makeFont(int pixelHeight, bool bold = false);

} // namespace levi_voicechat::ui
