#include "render/HudRenderer.hpp"

#include "core/ModuleRegistry.hpp"

#include <ll/api/event/EventBus.h>
#include <ll/api/event/render/UIRenderEvent.h>
#include <ll/api/memory/Hook.h>
#include <ll/api/service/TargetedBedrock.h>

#include <mc/client/game/ClientInstance.h>
#include <mc/client/game/IMinecraftGame.h>
#include <mc/client/gui/Font.h>
#include <mc/client/gui/FontRepository.h>
#include <mc/client/gui/TextAlignment.h>
#include <mc/client/gui/TextMeasureData.h>
#include <mc/client/gui/CaretMeasureData.h>
#include <mc/client/renderer/screen/MinecraftUIRenderContext.h>
#include <mc/deps/core/utility/ServiceLocator.h>
#include <mc/deps/input/RectangleArea.h>

#include <windows.h>

#include <chrono>
#include <mutex>

namespace bedrock_tools {
namespace {

using Clock = std::chrono::steady_clock;

int64_t toStamp(Clock::time_point t) noexcept { return t.time_since_epoch().count(); }

// Font used for this frame's text, taken from the game itself (same acquisition as the
// Levi Music HUD, which renders reliably on current clients).
::Font* gFrameFont = nullptr;

::Font* acquireFont(MinecraftUIRenderContext& ctx, ClientInstance* client) {
    if (client) {
        try {
            auto repo = client->getMinecraftGame().getFontRepository().get().get();
            if (repo) {
                if (repo->mUIFontHandle.get().mDefaultFont) return repo->mUIFontHandle.get().mDefaultFont.get();
                if (repo->mFontHandle.get().mDefaultFont) return repo->mFontHandle.get().mDefaultFont.get();
            }
        } catch (...) {
        }
    }
    try {
        auto& dbg = ctx.mDebugTextFontHandle.get();
        if (dbg.mDefaultFont) return dbg.mDefaultFont.get();
    } catch (...) {
    }
    return nullptr;
}

::RectangleArea makeArea(float x0, float y0, float x1, float y1, float ox, float oy) noexcept {
    ::RectangleArea a{};
    a._x0 = x0 + ox;
    a._y0 = y0 + oy;
    a._x1 = x1 + ox;
    a._y1 = y1 + oy;
    return a;
}

HudRenderer* gRenderer = nullptr;

LL_TYPE_INSTANCE_HOOK(
    BtFlushTextHook,
    ll::memory::HookPriority::Normal,
    MinecraftUIRenderContext,
    &MinecraftUIRenderContext::$flushText,
    void,
    float                  deltaTime,
    ::std::optional<float> obfuscateSwitchTime
) {
    if (gRenderer) gRenderer->onFlush(this);
    origin(deltaTime, obfuscateSwitchTime);
}

ClientInstance* currentClient() {
    auto ref = ll::service::getClientInstance();
    return ref.has_value() ? &ref.value() : nullptr;
}

} // namespace

// ---- Draw facade -------------------------------------------------------------------------------

void Draw::fill(float x0, float y0, float x1, float y1, float r, float g, float b, float a) const {
    auto* rc = static_cast<MinecraftUIRenderContext*>(ctx);
    rc->fillRectangle(makeArea(x0, y0, x1, y1, ox, oy), ::mce::Color(r, g, b, a), 1.0f);
}

void Draw::outline(float x0, float y0, float x1, float y1, float r, float g, float b, float a) const {
    auto* rc = static_cast<MinecraftUIRenderContext*>(ctx);
    rc->drawRectangle(makeArea(x0, y0, x1, y1, ox, oy), ::mce::Color(r, g, b, a), 1.0f, 1);
}

void Draw::text(
    float x, float y, float w, float h, std::string const& str, float r, float g, float b, float a, float scale
) const {
    auto*          rc    = static_cast<MinecraftUIRenderContext*>(ctx);
    ::TextMeasureData data{scale, 0.0f, true, false, false, ::ui::TextAlignment::Left};
    ::CaretMeasureData    caret{0, false};
    std::string           s = str;
    ::mce::Color          color(r, g, b, a);
    if (gFrameFont) {
        rc->drawText(*gFrameFont, makeArea(x, y, x + w, y + h, ox, oy), std::move(s), color, 1.0f, ::ui::TextAlignment::Left, data, caret);
    } else {
        rc->drawDebugText(makeArea(x, y, x + w, y + h, ox, oy), std::move(s), color, 1.0f, ::ui::TextAlignment::Left, data, caret);
    }
}

float Draw::textWidth(std::string const& str, float scale) const {
    auto* rc = static_cast<MinecraftUIRenderContext*>(ctx);
    if (!gFrameFont) return (float)str.size() * 8.f * scale;
    try {
        return (float)rc->getLineLength(*gFrameFont, str, scale, false);
    } catch (...) {
        return (float)str.size() * 8.f * scale;
    }
}

// ---- HudRenderer --------------------------------------------------------------------------------

HudRenderer& HudRenderer::get() {
    static HudRenderer r;
    return r;
}

void HudRenderer::start() {
    if (!mHookInstalled) mHookInstalled = (BtFlushTextHook::hook() == 0);
    gRenderer = this;
}

void HudRenderer::stop() {
    if (mHookInstalled) {
        try { BtFlushTextHook::unhook(); } catch (...) {}
        mHookInstalled = false;
    }
    gRenderer = nullptr;
    mArmed    = false;
}

bool HudRenderer::hudActive() const {
    ClientInstance* client = currentClient();
    if (!client || client->isShowingMenu() || client->isShowingPauseScreen()) return false;
    return client->getLocalPlayer() != nullptr && client->getMinecraftGame().isInGame();
}

void HudRenderer::onFlush(void* ctx) {
    try {
        if (!mArmed || !hudActive()) return;
        auto* client = currentClient();
        if (!client) return;
        auto* mctx = static_cast<MinecraftUIRenderContext*>(ctx);
        auto  clip = mctx->getFullClippingRectangle();
        float const ox = clip._x0;
        float const oy = clip._y0;
        float const sw = clip._x1 - clip._x0;
        float const sh = clip._y1 - clip._y0;
        if (!(sw > 0.f && sh > 0.f)) return;

        gFrameFont = acquireFont(*mctx, client);
        Draw draw;
        draw.ctx = ctx;
        draw.ox  = ox;
        draw.oy  = oy;
        ModuleRegistry::get().onFrame(draw, ox, oy, sw, sh);
        gFrameFont = nullptr;
    } catch (...) {
        gFrameFont = nullptr;
    }
}

// ---- render-listener wiring (arm the flush draw each frame) --------------------------------------

void registerRenderArm() {
    static bool done = false;
    if (done) return;
    done = true;
    auto& bus = ll::event::EventBus::getInstance();
    static auto listener = bus.emplaceListener<ll::event::render::AfterUIRenderEvent>(
        [](ll::event::render::AfterUIRenderEvent& ev) {
            auto& hud = HudRenderer::get();
            if (!hud.hudActive()) {
                hud.setArmed(false);
                return;
            }
            // Arm only for the HUD screen so menus never get HUD content drawn into their
            // text queue.
            try {
                hud.setArmed(ev.screenView().getScreenName() == "hud_screen");
            } catch (...) {
                hud.setArmed(false);
            }
        }
    );
}

} // namespace bedrock_tools
