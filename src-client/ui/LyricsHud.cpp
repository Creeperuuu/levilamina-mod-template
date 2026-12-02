#include "ui/LyricsHud.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

#include <ll/api/event/EventBus.h>
#include <ll/api/event/render/UIRenderEvent.h>
#include <ll/api/service/TargetedBedrock.h>

#include <mc/client/game/ClientInstance.h>
#include <mc/client/game/IMinecraftGame.h>
#include <mc/client/renderer/screen/MinecraftUIRenderContext.h>
#include <mc/client/gui/TextAlignment.h>
#include <mc/client/gui/TextMeasureData.h>
#include <mc/client/gui/CaretMeasureData.h>
#include <mc/deps/core/math/Color.h>
#include <mc/deps/input/RectangleArea.h>

namespace levi_music::ui {
namespace {

size_t utf8Length(std::string const& value) {
    size_t count = 0;
    for (unsigned char c : value)
        if ((c & 0xC0) != 0x80) ++count;
    return count;
}

float roughWidth(std::string const& value, float scale) {
    return static_cast<float>(utf8Length(value)) * 6.0f * scale;
}

void drawText(MinecraftUIRenderContext& ctx, float x, float y, float width,
              std::string const& value, ::mce::Color const& color, float scale,
              ::ui::TextAlignment alignment) {
    if (value.empty() || width <= 0.f) return;
    ::RectangleArea area{};
    area._x0 = x;
    area._y0 = y;
    area._x1 = x + width;
    area._y1 = y + 12.f * scale;
    ::TextMeasureData measure{scale, 0.0f, true, false, false, alignment};
    ::CaretMeasureData caret{0, false};
    ctx.drawDebugText(area, std::string(value), color, 1.0f, alignment, measure, caret);
}

} // namespace

bool LyricsHud::enable(std::shared_ptr<ll::mod::NativeMod> const& self, Config& config,
                       player::PlayerApi& player, lyrics::Service& lyrics) {
    mConfig = &config;
    mPlayer = &player;
    mLyrics = &lyrics;

    auto& bus = ll::event::EventBus::getInstance();
    if (!mRenderListener) {
        mRenderListener = bus.emplaceListener<ll::event::render::AfterUIRenderEvent>(
            [this](ll::event::render::AfterUIRenderEvent& ev) { onRender(ev); },
            ll::event::EventPriority::Low, self
        );
    }
    return static_cast<bool>(mRenderListener);
}

void LyricsHud::disable() {
    if (mRenderListener) {
        try {
            ll::event::EventBus::getInstance().removeListener(mRenderListener);
        } catch (...) {}
        mRenderListener.reset();
    }
    mConfig = nullptr;
    mPlayer = nullptr;
    mLyrics = nullptr;
}

void LyricsHud::onRender(ll::event::render::AfterUIRenderEvent& ev) noexcept {
    try {
        if (!mConfig || !mPlayer || !mLyrics || !mConfig->lyricsHudEnabled) return;
        if (ev.screenView().getScreenName() != "hud_screen") return;

        auto clientRef = ll::service::getClientInstance();
        if (!clientRef.has_value()) return;
        auto& client = clientRef.value();
        if (client.getLocalPlayer() == nullptr || !client.getMinecraftGame().isInGame()) return;

        auto playback = mPlayer->snapshot();
        if (!playback.hasCurrent ||
            (playback.state != player::State::Playing && playback.state != player::State::Paused)) return;

        mLyrics->updateTrack(playback.current, playback.lengthMs, mConfig->lyricsHudWordSync);
        auto lyricState = mLyrics->snapshot();

        auto& ctx = ev.uiRenderContext();
        auto clip = ctx.getFullClippingRectangle();
        float const screenW = clip._x1 - clip._x0;
        float const screenH = clip._y1 - clip._y0;
        if (screenW <= 0.f || screenH <= 0.f) return;

        float const scale = std::clamp(mConfig->lyricsHudScale, 0.6f, 2.0f);
        float const anchorX = clip._x0 + screenW * std::clamp(mConfig->lyricsHudX, 0.0f, 1.0f);
        float const anchorY = clip._y0 + screenH * std::clamp(mConfig->lyricsHudY, 0.0f, 1.0f);
        float const maxWidth = std::min(screenW * 0.90f, 900.f * scale);
        float const rowH = 13.f * scale;

        ::mce::Color const white(0.96f, 0.97f, 1.0f, 1.0f);
        ::mce::Color const muted(0.72f, 0.76f, 0.82f, 1.0f);
        ::mce::Color const active(0.35f, 1.0f, 0.48f, 1.0f);
        ::mce::Color const panel(0.015f, 0.02f, 0.035f, 1.0f);

        int current = -1;
        if (lyricState.loaded) {
            for (size_t i = 0; i < lyricState.lines.size(); ++i) {
                if (playback.positionMs >= lyricState.lines[i].startMs) current = static_cast<int>(i);
                else break;
            }
        }

        std::string currentText;
        if (current >= 0) currentText = lyricState.lines[static_cast<size_t>(current)].text;
        else if (!lyricState.loaded) currentText = lyricState.status.empty() ? "♪ Loading lyrics..." : "♪ " + lyricState.status;

        std::string previousText, nextText;
        if (current > 0) previousText = lyricState.lines[static_cast<size_t>(current - 1)].text;
        if (current >= 0 && static_cast<size_t>(current + 1) < lyricState.lines.size())
            nextText = lyricState.lines[static_cast<size_t>(current + 1)].text;

        int rows = 1 + (!previousText.empty() ? 1 : 0) + (!nextText.empty() ? 1 : 0);
        float const totalH = rows * rowH + 12.f * scale;
        float const left = std::clamp(anchorX - maxWidth * 0.5f, clip._x0 + 4.f, clip._x1 - maxWidth - 4.f);
        float const top = std::clamp(anchorY - totalH * 0.5f, clip._y0 + 4.f, clip._y1 - totalH - 4.f);

        if (mConfig->lyricsHudBackground) {
            ::RectangleArea bg{};
            bg._x0 = left;
            bg._y0 = top;
            bg._x1 = left + maxWidth;
            bg._y1 = top + totalH;
            ctx.fillRectangle(bg, panel, 0.58f);
        }

        float y = top + 6.f * scale;
        if (!previousText.empty()) {
            drawText(ctx, left + 8.f * scale, y, maxWidth - 16.f * scale,
                     previousText, muted, 0.78f * scale, static_cast<::ui::TextAlignment>(2));
            y += rowH;
        }

        if (!currentText.empty()) {
            auto const& line = current >= 0 ? lyricState.lines[static_cast<size_t>(current)] : lyrics::Line{};
            if (mConfig->lyricsHudWordSync && current >= 0 && !line.words.empty()) {
                float totalWidth = 0.f;
                for (auto const& word : line.words) totalWidth += roughWidth(word.text, scale);
                float x = anchorX - totalWidth * 0.5f;
                for (auto const& word : line.words) {
                    float w = roughWidth(word.text, scale) + 3.f * scale;
                    bool const isActive = playback.positionMs >= word.startMs && playback.positionMs < word.endMs;
                    drawText(ctx, x, y, w + 4.f * scale, word.text, isActive ? active : white,
                             scale, static_cast<::ui::TextAlignment>(0));
                    x += w;
                }
            } else {
                std::string formatted = mConfig->lyricsHudPrefix;
                constexpr char token[] = "{currLrc}";
                size_t at = 0;
                while ((at = formatted.find(token, at)) != std::string::npos) {
                    formatted.replace(at, sizeof(token) - 1, currentText);
                    at += currentText.size();
                }
                drawText(ctx, left + 8.f * scale, y, maxWidth - 16.f * scale,
                         formatted, current >= 0 ? active : white, scale, ::ui::TextAlignment::Center);
            }
            y += rowH;
        }

        if (!nextText.empty()) {
            drawText(ctx, left + 8.f * scale, y, maxWidth - 16.f * scale,
                     nextText, muted, 0.78f * scale, ::ui::TextAlignment::Center);
        }

        ctx.flushText(0.016f, std::nullopt);
    } catch (...) {
        // Rendering must never interrupt the game's UI frame.
    }
}

} // namespace levi_music::ui
