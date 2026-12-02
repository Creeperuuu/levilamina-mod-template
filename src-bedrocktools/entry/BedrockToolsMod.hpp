#pragma once

// PC port of BedrockTools (https://github.com/Creeperuuu/BedrockTools): the Android original is
// a LeviLauncher mod that hooks libminecraftpe.so through resolved signatures; this port is a
// LeviLamina Windows client mod that reaches the same game state through the LeviLamina SDK and
// renders HUD modules through the proven MinecraftUIRenderContext::$flushText hook.

#include <ll/api/mod/NativeMod.h>
#include <ll/api/event/Listener.h>

#include <atomic>

namespace bedrock_tools {

class BedrockToolsMod {
public:
    static BedrockToolsMod& getInstance();

    BedrockToolsMod() : mSelf(*ll::mod::NativeMod::current()) {}

    [[nodiscard]] ll::mod::NativeMod& getSelf() const { return mSelf; }

    bool running() const { return mEnabled; }
    void saveConfigNow();

    bool load();
    bool enable();
    bool disable();

private:
    ll::mod::NativeMod&      mSelf;
    std::atomic<bool>        mEnabled{false};
    int                      mMenuKey = 0x76; // VK_F7, opens the settings window
    ll::event::ListenerPtr   mKeyListener{};
    void*                    mMenu = nullptr; // SettingsWindow (pimpl to keep windows.h out of headers)
};

} // namespace bedrock_tools
