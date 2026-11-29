#pragma once

#include <atomic>
#include <thread>

#include "Config.h"
#include "audio/MicTest.h"
#include "ui/HudOverlay.h"
#include "ui/VoiceGui.h"
#include "voice/VoiceSession.h"
#include "ll/api/mod/NativeMod.h"

namespace levi_voicechat {

class VoiceChatMod {

public:
    static VoiceChatMod& getInstance();

    VoiceChatMod() : mSelf(*ll::mod::NativeMod::current()) {}

    [[nodiscard]] ll::mod::NativeMod& getSelf() const { return mSelf; }
    [[nodiscard]] Config&             getConfig() { return mConfig; }
    [[nodiscard]] audio::MicTest&     getMicTest() { return mMicTest; }
    [[nodiscard]] voice::VoiceSession& getSession() { return mSession; }

    // Parses and connects with the given connection string. Returns an empty string on success.
    std::string connectVoice(std::string const& connection);
    void        disconnectVoice();

    /// @return True if the mod is loaded successfully.
    bool load();

    /// @return True if the mod is enabled successfully.
    bool enable();

    /// @return True if the mod is disabled successfully.
    bool disable();

private:
    void applyConfigToSession();
    void saveSettings();
    void runMicTestMeter();
    void stopMicTest();

    ll::mod::NativeMod& mSelf;
    Config              mConfig;
    audio::MicTest      mMicTest;
    voice::VoiceSession mSession;
    ui::HudOverlay      mHud;
    ui::VoiceGui        mGui;
    std::thread         mMeterThread;
    std::atomic<bool>   mMeterRun{false};
};

} // namespace levi_voicechat
