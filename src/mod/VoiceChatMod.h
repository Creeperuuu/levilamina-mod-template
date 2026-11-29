#pragma once

#include <atomic>
#include <thread>

#include "Config.h"
#include "audio/MicTest.h"
#include "ll/api/mod/NativeMod.h"

namespace levi_voicechat {

class VoiceChatMod {

public:
    static VoiceChatMod& getInstance();

    VoiceChatMod() : mSelf(*ll::mod::NativeMod::current()) {}

    [[nodiscard]] ll::mod::NativeMod& getSelf() const { return mSelf; }
    [[nodiscard]] Config&             getConfig() { return mConfig; }
    [[nodiscard]] audio::MicTest&     getMicTest() { return mMicTest; }

    /// @return True if the mod is loaded successfully.
    bool load();

    /// @return True if the mod is enabled successfully.
    bool enable();

    /// @return True if the mod is disabled successfully.
    bool disable();

private:
    void runMicTestMeter();
    void stopMicTest();

    ll::mod::NativeMod& mSelf;
    Config              mConfig;
    audio::MicTest      mMicTest;
    std::thread         mMeterThread;
    std::atomic<bool>   mMeterRun{false};
};

} // namespace levi_voicechat
