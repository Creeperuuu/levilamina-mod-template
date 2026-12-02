#pragma once

// PC port of BedrockTools' UiRenderPass: on Android the HUD hooks MinecraftUIRenderContext's
// DrawText (to capture the game font) and Finish (to draw module content at the end of the UI
// pass). The PC equivalent is exactly what Levi Music proved works on current clients: hook
// MinecraftUIRenderContext::$flushText and draw right before the game consumes the queued UI
// text - anything queued there is guaranteed to render, with the font taken from the game's
// own FontRepository.

#include <optional>
#include <string>

namespace bedrock_tools {

// Drawing facade handed to modules each frame. Coordinates are client-screen pixels; the
// renderer adds the game's UI origin offset automatically.
struct Draw {
    // opaque backing (HudRenderer forwards into MinecraftUIRenderContext)
    void* ctx = nullptr;
    float ox = 0.f, oy = 0.f;

    void fill(float x0, float y0, float x1, float y1, float r, float g, float b, float a) const;
    void outline(float x0, float y0, float x1, float y1, float r, float g, float b, float a) const;
    // text is UTF-8; scale 1.0 ~ 12px UI font size, 0.85 is a comfortable HUD size
    void text(float x, float y, float w, float h, std::string const& str, float r, float g, float b, float a, float scale = 0.85f) const;
    float textWidth(std::string const& str, float scale = 0.85f) const;
};

class HudRenderer {
public:
    static HudRenderer& get();

    void start(); // install the flushText hook
    void stop();  // uninstall

    // The render listener keeps the draw armed while the player is in a world on the HUD
    // screen; the flush hook has no ScreenView to ask.
    void setArmed(bool armed) { mArmed = armed; }
    bool armed() const { return mArmed; }

    // Called from the flushText hook. `ctx` is the MinecraftUIRenderContext.
    void onFlush(void* ctx);

    bool hudActive() const; // in a world, not in menus

private:
    bool mArmed         = false;
    bool mHookInstalled = false;
};

// Installs the one-time AfterUIRenderEvent listener that arms the flush draw each frame.
void registerRenderArm();

} // namespace bedrock_tools
