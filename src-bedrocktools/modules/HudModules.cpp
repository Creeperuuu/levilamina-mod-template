#include "modules/HudModules.hpp"
#include "core/ModuleRegistry.hpp"
#include "render/HudRenderer.hpp"

#include <ll/api/service/TargetedBedrock.h>

#include <mc/client/game/ClientInstance.h>
#include <mc/client/player/LocalPlayer.h>
#include <mc/deps/shared_types/legacy/actor/ArmorSlot.h>
#include <mc/world/actor/Actor.h>
#include <mc/world/actor/player/Inventory.h>
#include <mc/world/actor/player/Player.h>
#include <mc/world/container/Container.h>
#include <mc/world/effect/MobEffectInstance.h>
#include <mc/world/item/ItemStack.h>
#include <mc/world/item/ItemStackBase.h>
#include <mc/world/level/Level.h>

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <chrono>

namespace bedrock_tools {
namespace {

ClientInstance* currentClient() {
    auto ref = ll::service::getClientInstance();
    return ref.has_value() ? &ref.value() : nullptr;
}

::Player* currentPlayer() {
    auto* client = currentClient();
    if (!client) return nullptr;
    return static_cast<::Player*>(client->getLocalPlayer());
}

constexpr float kPanelBg[4] = {0.06f, 0.07f, 0.10f, 0.55f};
constexpr float kWhite[4]   = {0.96f, 0.97f, 1.00f, 1.0f};
constexpr float kAccent[4]  = {0.22f, 0.56f, 0.90f, 1.0f};
constexpr float kDim[4]     = {0.75f, 0.79f, 0.86f, 1.0f};
constexpr float kGreen[4]   = {0.30f, 0.75f, 0.45f, 1.0f};

// Anchor a box of the given size inside the chosen screen corner.
void anchorRect(int corner, float ox, float oy, float sw, float sh, float w, float h, float& x, float& y) {
    float const m = 12.f;
    switch (corner & 3) {
    case 0: x = ox + m;        y = oy + m; break;
    case 1: x = ox + sw - m - w; y = oy + m; break;
    case 2: x = ox + m;        y = oy + sh - m - h; break;
    default: x = ox + sw - m - w; y = oy + sh - m - h; break;
    }
}

void drawLine(Draw const& d, float x, float y, std::string const& s, float const (&color)[4], int corner, float ox, float oy, float sw, float sh, float scale = 0.85f) {
    float const w = d.textWidth(s, scale) + 12.f;
    float const h = 16.f * (scale / 0.85f) + 6.f;
    float px = 0.f, py = 0.f;
    anchorRect(corner, ox, oy, sw, sh, w, h, px, py);
    d.fill(px, py, px + w, py + h, kPanelBg[0], kPanelBg[1], kPanelBg[2], kPanelBg[3]);
    d.text(px + 6.f, py + 2.f, w - 8.f, h - 4.f, s, color[0], color[1], color[2], color[3], scale);
}

int countItems(::Player* player, char const* nameMatch) {
    if (!player) return 0;
    int total = 0;
    try {
        ::Container& inv = player->getInventory();
        int const    n   = inv.getContainerSize();
        for (int i = 0; i < n; ++i) {
            ::ItemStack const& it = inv.getItem(i);
            if (it.mCount == 0) continue;
            std::string nm = it.getName();
            if (nm.find(nameMatch) != std::string::npos) total += it.mCount;
        }
        ::ItemStack const& off = player->getOffhandSlot();
        if (off.mCount > 0) {
            std::string nm = off.getName();
            if (nm.find(nameMatch) != std::string::npos) total += off.mCount;
        }
    } catch (...) {
    }
    return total;
}

} // namespace

// ---- Keystrokes ---------------------------------------------------------------------------------

void KeystrokesModule::onKey(int vk, bool down) {
    switch (vk) {
    case 'W': w.store(down); break;
    case 'A': a.store(down); break;
    case 'S': s.store(down); break;
    case 'D': d.store(down); break;
    case VK_SPACE: space.store(down); break;
    case VK_SHIFT: shift.store(down); break;
    default: break;
    }
}

void KeystrokesModule::onFrame(Draw& dr, float ox, float oy, float sw, float sh) {
    float const size = 26.f;
    float const gap  = 3.f;
    // centered block: W on top, A S D below, space bar under that, then sneak
    float totalW = size * 3.f + gap * 2.f;
    float px     = ox + sw - 12.f - totalW;
    float py     = oy + sh - 12.f - (size * 3.f + gap * 2.f + 12.f);
    if ((corner & 3) == 0) { // allow top-left placement too
        px = ox + 12.f;
        py = oy + 12.f;
    }

    auto box = [&](float x, float y, float bw, float bh, bool pressed, char const* label) {
        dr.fill(x, y, x + bw, y + bh, kPanelBg[0], kPanelBg[1], kPanelBg[2], kPanelBg[3]);
        if (pressed) dr.fill(x, y, x + bw, y + bh, kAccent[0], kAccent[1], kAccent[2], 0.45f);
        dr.outline(x, y, x + bw, y + bh, kWhite[0], kWhite[1], kWhite[2], 0.7f);
        if (label) {
            float tw = dr.textWidth(label, 0.85f);
            dr.text(x + (bw - tw) / 2.f, y + bh / 2.f - 8.f, tw + 2.f, 16.f, label, kWhite[0], kWhite[1], kWhite[2], 1.0f);
        }
    };

    box(px + size + gap, py, size, size, w.load(), "W");
    box(px, py + size + gap, size, size, a.load(), "A");
    box(px + size + gap, py + size + gap, size, size, s.load(), "S");
    box(px + (size + gap) * 2.f, py + size + gap, size, size, d.load(), "D");
    box(px, py + (size + gap) * 2.f, totalW, size, space.load(), nullptr);
    box(px, py + (size + gap) * 2.f + size + gap, totalW, 12.f, shift.load(), nullptr);
}

// ---- PlayerCoords --------------------------------------------------------------------------------

void PlayerCoordsModule::onFrame(Draw& d, float ox, float oy, float sw, float sh) {
    auto* p = currentPlayer();
    if (!p) return;
    try {
        ::Vec3 const& pos = p->getPosition();
        char          buf[96];
        std::snprintf(buf, sizeof(buf), "XYZ: %.1f / %.1f / %.1f", pos.x, pos.y, pos.z);
        drawLine(d, 0, 0, buf, kWhite, corner, ox, oy, sw, sh);
    } catch (...) {
    }
}

// ---- SpeedDisplay ---------------------------------------------------------------------------------

void SpeedDisplayModule::onFrame(Draw& d, float ox, float oy, float sw, float sh) {
    auto* p = currentPlayer();
    if (!p) return;
    try {
        ::Vec3 const& pos  = p->getPosition();
        auto const    now  = std::chrono::steady_clock::now().time_since_epoch().count();
        if (mLastNs > 0) {
            double const dt = double(now - mLastNs) / 1e9;
            if (dt > 0.01 && dt < 1.0) {
                float const dx = pos.x - mLastX;
                float const dz = pos.z - mLastZ;
                float const speed = float(std::sqrt(dx * dx + dz * dz) / dt);
                mSmoothed = mSmoothed * 0.8f + speed * 0.2f;
            }
        }
        mLastNs = now;
        mLastX  = pos.x;
        mLastZ  = pos.z;
        char buf[48];
        std::snprintf(buf, sizeof(buf), "Speed: %.1f m/s", mSmoothed);
        drawLine(d, 0, 0, buf, kWhite, corner, ox, oy, sw, sh);
    } catch (...) {
    }
}

// ---- Compass --------------------------------------------------------------------------------------

void CompassModule::onFrame(Draw& d, float ox, float oy, float sw, float sh) {
    auto* p = currentPlayer();
    if (!p) return;
    try {
        float yaw = p->getRotation().y;
        yaw       = std::fmod(std::fmod(yaw, 360.f) + 360.f, 360.f);
        static char const* dirs[8] = {"South", "South-West", "West", "North-West", "North", "North-East", "East", "South-East"};
        int const idx = int(std::lround(yaw / 45.f)) % 8;
        char buf[64];
        std::snprintf(buf, sizeof(buf), "Facing: %s (%.0f)", dirs[idx], yaw);
        drawLine(d, 0, 0, buf, kWhite, corner, ox, oy, sw, sh);
    } catch (...) {
    }
}

// ---- WorldTime --------------------------------------------------------------------------------------

void WorldTimeModule::onFrame(Draw& d, float ox, float oy, float sw, float sh) {
    auto* p = currentPlayer();
    if (!p) return;
    try {
        int const ticks = p->getLevel().getTime() % 24000;
        // Bedrock world time: tick 0 = 06:00.
        int const hh = (ticks / 1000 + 6) % 24;
        int const mm = int((ticks % 1000) * 60 / 1000);
        char buf[48];
        std::snprintf(buf, sizeof(buf), "World time: %02d:%02d", hh, mm);
        drawLine(d, 0, 0, buf, kWhite, corner, ox, oy, sw, sh);
    } catch (...) {
    }
}

// ---- ArmorHud ---------------------------------------------------------------------------------------

void ArmorHudModule::onFrame(Draw& d, float ox, float oy, float sw, float sh) {
    auto* p = currentPlayer();
    if (!p) return;
    try {
        static char const* slotNames[4] = {"Helmet: ", "Chestplate: ", "Leggings: ", "Boots: "};
        for (int i = 0; i < 4; ++i) {
            ::ItemStack const& it = p->getArmor(static_cast<::SharedTypes::Legacy::ArmorSlot>(i));
            std::string line = slotNames[i];
            if (it.mCount == 0) {
                line += "-";
                drawLine(d, 0, 0, line, kDim, corner, ox, oy, sw, sh);
            } else {
                line += it.getName();
                drawLine(d, 0, 0, line, kGreen, corner, ox, oy, sw, sh);
            }
        }
    } catch (...) {
    }
}

// ---- Totem / Arrow counters --------------------------------------------------------------------------

void TotemCounterModule::onFrame(Draw& d, float ox, float oy, float sw, float sh) {
    auto* p = currentPlayer();
    if (!p) return;
    int const n = countItems(p, "Totem");
    char      buf[48];
    std::snprintf(buf, sizeof(buf), "Totems: %d", n);
    drawLine(d, 0, 0, buf, n > 0 ? kGreen : kDim, corner, ox, oy, sw, sh);
}

void ArrowCounterModule::onFrame(Draw& d, float ox, float oy, float sw, float sh) {
    auto* p = currentPlayer();
    if (!p) return;
    int const n = countItems(p, "Arrow");
    char      buf[48];
    std::snprintf(buf, sizeof(buf), "Arrows: %d", n);
    drawLine(d, 0, 0, buf, n > 0 ? kWhite : kDim, corner, ox, oy, sw, sh);
}

// ---- PotionHud ---------------------------------------------------------------------------------------

void PotionHudModule::onFrame(Draw& d, float ox, float oy, float sw, float sh) {
    auto* p = currentPlayer();
    if (!p) return;
    try {
        // Bedrock effect ids (stable numeric ids): 1 Speed, 5 Strength, 10 Regeneration,
        // 11 Resistance, 12 Fire Resistance, 14 Invisibility, 16 Night Vision, 22 Absorption,
        // 23 Saturation, 8 Jump Boost, 3 Haste.
        static char const* names[6] = {"Speed", "Strength", "Regeneration", "Fire Resistance", "Invisibility", "Night Vision"};
        static int const   ids[6]   = {1, 5, 10, 12, 14, 16};
        for (int i = 0; i < 6; ++i) {
            ::MobEffectInstance const* e = p->getEffect(static_cast<unsigned int>(ids[i]));
            if (!e) continue;
            std::string line = std::string(names[i]) + " active";
            drawLine(d, 0, 0, line, kAccent, corner, ox, oy, sw, sh);
        }
    } catch (...) {
    }
}

// ---- registration -------------------------------------------------------------------------------------

void registerHudModules() {
    auto& r = ModuleRegistry::get();
    if (r.find("bedrocktools.Keystrokes")) return;
    r.emplace<KeystrokesModule>();
    r.emplace<PlayerCoordsModule>();
    r.emplace<SpeedDisplayModule>();
    r.emplace<CompassModule>();
    r.emplace<WorldTimeModule>();
    r.emplace<ArmorHudModule>();
    r.emplace<TotemCounterModule>();
    r.emplace<ArrowCounterModule>();
    r.emplace<PotionHudModule>();
}

} // namespace bedrock_tools
