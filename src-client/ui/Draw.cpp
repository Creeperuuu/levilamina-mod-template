#include "ui/Draw.h"

namespace levi_voicechat::ui {

namespace {
struct Pen {
    HDC     dc;
    HPEN    pen;
    HGDIOBJ old;
    Pen(HDC d, COLORREF c, int w) : dc(d), pen(CreatePen(PS_SOLID, w, c)), old(SelectObject(d, pen)) {}
    ~Pen() {
        SelectObject(dc, old);
        DeleteObject(pen);
    }
};
struct Brush {
    HDC     dc;
    HBRUSH  brush;
    HGDIOBJ old;
    Brush(HDC d, COLORREF c) : dc(d), brush(CreateSolidBrush(c)), old(SelectObject(d, brush)) {}
    Brush(HDC d, HBRUSH nullBrush) : dc(d), brush(nullptr), old(SelectObject(d, nullBrush)) {}
    ~Brush() {
        SelectObject(dc, old);
        if (brush) DeleteObject(brush);
    }
};
int px(int s, double f) { return static_cast<int>(s * f + 0.5); }
int lineWidth(int s) { return s / 12 < 2 ? 2 : s / 12; }
} // namespace

void drawMicIcon(HDC dc, int x, int y, int s, COLORREF color, bool slashed) {
    int w = lineWidth(s);
    {
        Pen   pen(dc, color, w);
        Brush brush(dc, color);
        RoundRect(dc, x + px(s, 0.36), y + px(s, 0.06), x + px(s, 0.64), y + px(s, 0.54), px(s, 0.28), px(s, 0.28));
    }
    {
        Pen   pen(dc, color, w);
        Brush nb(dc, static_cast<HBRUSH>(GetStockObject(NULL_BRUSH)));
        int   l = x + px(s, 0.22), r = x + px(s, 0.78), t = y + px(s, 0.2), b = y + px(s, 0.72);
        int   mid = (t + b) / 2;
        Arc(dc, l, t, r, b, l, mid, r, mid);
        MoveToEx(dc, x + px(s, 0.5), y + px(s, 0.72), nullptr);
        LineTo(dc, x + px(s, 0.5), y + px(s, 0.9));
        MoveToEx(dc, x + px(s, 0.34), y + px(s, 0.9), nullptr);
        LineTo(dc, x + px(s, 0.66), y + px(s, 0.9));
    }
    if (slashed) {
        Pen outline(dc, RGB(0, 0, 0), w + 3);
        MoveToEx(dc, x + px(s, 0.14), y + px(s, 0.1), nullptr);
        LineTo(dc, x + px(s, 0.86), y + px(s, 0.92));
        Pen red(dc, RGB(235, 60, 60), w + 1);
        MoveToEx(dc, x + px(s, 0.14), y + px(s, 0.1), nullptr);
        LineTo(dc, x + px(s, 0.86), y + px(s, 0.92));
    }
}

void drawSpeakerIcon(HDC dc, int x, int y, int s, COLORREF color, bool slashed) {
    int w = lineWidth(s);
    {
        Pen   pen(dc, color, 1);
        Brush brush(dc, color);
        POINT pts[6] = {
            {x + px(s, 0.08), y + px(s, 0.38)}, {x + px(s, 0.28), y + px(s, 0.38)}, {x + px(s, 0.52), y + px(s, 0.16)},
            {x + px(s, 0.52), y + px(s, 0.84)}, {x + px(s, 0.28), y + px(s, 0.62)}, {x + px(s, 0.08), y + px(s, 0.62)},
        };
        Polygon(dc, pts, 6);
    }
    if (!slashed) {
        Pen   pen(dc, color, w);
        Brush nb(dc, static_cast<HBRUSH>(GetStockObject(NULL_BRUSH)));
        int   cx = x + px(s, 0.52), cy = y + px(s, 0.5);
        for (double r : {0.18, 0.32}) {
            int rr = px(s, r);
            Arc(dc, cx - rr, cy - rr, cx + rr, cy + rr, cx, cy - rr, cx, cy + rr);
        }
    } else {
        Pen outline(dc, RGB(0, 0, 0), w + 3);
        MoveToEx(dc, x + px(s, 0.14), y + px(s, 0.1), nullptr);
        LineTo(dc, x + px(s, 0.86), y + px(s, 0.92));
        Pen red(dc, RGB(235, 60, 60), w + 1);
        MoveToEx(dc, x + px(s, 0.14), y + px(s, 0.1), nullptr);
        LineTo(dc, x + px(s, 0.86), y + px(s, 0.92));
    }
}

void drawWarningIcon(HDC dc, int x, int y, int s, COLORREF color) {
    {
        Pen   pen(dc, RGB(0, 0, 0), 2);
        Brush brush(dc, color);
        POINT pts[3] = {{x + s / 2, y + px(s, 0.08)}, {x + px(s, 0.96), y + px(s, 0.9)}, {x + px(s, 0.04), y + px(s, 0.9)}};
        Polygon(dc, pts, 3);
    }
    Pen   pen(dc, RGB(0, 0, 0), lineWidth(s) + 1);
    Brush brush(dc, RGB(0, 0, 0));
    MoveToEx(dc, x + s / 2, y + px(s, 0.36), nullptr);
    LineTo(dc, x + s / 2, y + px(s, 0.62));
    Ellipse(dc, x + s / 2 - 1, y + px(s, 0.72), x + s / 2 + 2, y + px(s, 0.75));
}

void drawGroupIcon(HDC dc, int x, int y, int s, COLORREF color) {
    Pen   pen(dc, color, 1);
    Brush brush(dc, color);
    auto  person = [&](double cx, double top, double scale) {
        int r  = px(s, 0.12 * scale);
        int hx = x + px(s, cx), hy = y + px(s, top);
        Ellipse(dc, hx - r, hy - r, hx + r, hy + r);
        int bw = px(s, 0.2 * scale), bt = hy + r + 1, bb = y + px(s, 0.9);
        RoundRect(dc, hx - bw, bt, hx + bw, bb, px(s, 0.2), px(s, 0.2));
    };
    person(0.22, 0.34, 0.8);
    person(0.78, 0.34, 0.8);
    person(0.5, 0.26, 1.0);
}

void drawSoundWaveIcon(HDC dc, int x, int y, int s, COLORREF color) {
    int   w = lineWidth(s);
    Pen   pen(dc, color, w);
    int   bars[5] = {30, 60, 90, 60, 30};
    for (int i = 0; i < 5; ++i) {
        int bx = x + px(s, 0.1 + i * 0.2);
        int h  = px(s, bars[i] / 100.0 * 0.8);
        MoveToEx(dc, bx, y + (s - h) / 2, nullptr);
        LineTo(dc, bx, y + (s + h) / 2);
    }
}

void drawOutlinedText(HDC dc, std::wstring const& text, int x, int y, COLORREF color, COLORREF outline) {
    int old = SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, outline);
    for (int dx = -1; dx <= 1; ++dx)
        for (int dy = -1; dy <= 1; ++dy)
            if (dx || dy) TextOutW(dc, x + dx, y + dy, text.c_str(), (int)text.size());
    SetTextColor(dc, color);
    TextOutW(dc, x, y, text.c_str(), (int)text.size());
    SetBkMode(dc, old);
}

HFONT makeFont(int pixelHeight, bool bold) {
    // NONANTIALIASED so text never blends with the colour-key background of the overlay.
    return CreateFontW(
        -pixelHeight, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI"
    );
}

} // namespace levi_voicechat::ui
