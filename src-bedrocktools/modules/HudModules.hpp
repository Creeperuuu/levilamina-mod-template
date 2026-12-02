#pragma once

// First-pass PC port of BedrockTools' HUD modules. The Android originals read game state
// through signature-resolved internals; on PC the same data comes from the LeviLamina SDK
// (Actor/Player/Container) plus input events, and drawing goes through the flushText hook.

#include "core/Module.hpp"

#include <atomic>
#include <string>

namespace bedrock_tools {

// Shows W/A/S/D + jump + sneak keys as boxes (Android: modules/hud/keystrokes.cpp; the PC
// version tracks keys from input events instead of the MoveInput component).
class KeystrokesModule : public Module {
public:
    KeystrokesModule() : Module("Keystrokes", "Show movement keys on screen") {}
    void onKey(int vk, bool down) override;
    void onFrame(Draw& draw, float ox, float oy, float sw, float sh) override;

    std::atomic<bool> w{false}, a{false}, s{false}, d{false};
    std::atomic<bool> space{false}, shift{false};
};

// XYZ position (Android: modules/hud/playercoords.cpp).
class PlayerCoordsModule : public Module {
public:
    PlayerCoordsModule() : Module("PlayerCoords", "Show your XYZ position") {}
    void onFrame(Draw& draw, float ox, float oy, float sw, float sh) override;
};

// Horizontal blocks/second (Android: modules/hud/speeddisplay.cpp).
class SpeedDisplayModule : public Module {
public:
    SpeedDisplayModule() : Module("SpeedDisplay", "Show horizontal speed in blocks per second") {}
    void onFrame(Draw& draw, float ox, float oy, float sw, float sh) override;

private:
    long long mLastNs   = 0;
    float     mLastX    = 0.f, mLastZ = 0.f;
    float     mSmoothed = 0.f;
};

// Direction facing (Android: modules/hud/compass.cpp).
class CompassModule : public Module {
public:
    CompassModule() : Module("Compass", "Show the direction you are facing") {}
    void onFrame(Draw& draw, float ox, float oy, float sw, float sh) override;
};

// In-game world time (Android: modules/hud/worldtime.cpp).
class WorldTimeModule : public Module {
public:
    WorldTimeModule() : Module("WorldTime", "Show the in-game time of day") {}
    void onFrame(Draw& draw, float ox, float oy, float sw, float sh) override;
};

// Armor pieces currently worn (Android: modules/hud/armorhud.cpp).
class ArmorHudModule : public Module {
public:
    ArmorHudModule() : Module("ArmorHud", "Show the armor pieces you are wearing") {}
    void onFrame(Draw& draw, float ox, float oy, float sw, float sh) override;
};

// Totems in inventory + offhand (Android: modules/hud/totemcounter.cpp).
class TotemCounterModule : public Module {
public:
    TotemCounterModule() : Module("TotemCounter", "Count totems of undying in your inventory") {}
    void onFrame(Draw& draw, float ox, float oy, float sw, float sh) override;
};

// Arrows in inventory (Android: modules/hud/arrowcounter.cpp).
class ArrowCounterModule : public Module {
public:
    ArrowCounterModule() : Module("ArrowCounter", "Count arrows in your inventory") {}
    void onFrame(Draw& draw, float ox, float oy, float sw, float sh) override;
};

// Active potion effects (Android: modules/hud/potionhud.cpp); effects are read from the SDK's
// Actor::getEffect by stable numeric id.
class PotionHudModule : public Module {
public:
    PotionHudModule() : Module("PotionHud", "Show your active potion effects") {}
    void onFrame(Draw& draw, float ox, float oy, float sw, float sh) override;
};

void registerHudModules();

} // namespace bedrock_tools
