#pragma once

#include <atomic>
#include <thread>

#include "Config.h"
#include "player/MusicPlayer.h"
#include "ui/GameUi.h"
#include "ll/api/mod/NativeMod.h"

namespace levi_music {

class MusicMod {

public:
    static MusicMod& getInstance();

    MusicMod() : mSelf(*ll::mod::NativeMod::current()) {}

    [[nodiscard]] ll::mod::NativeMod& getSelf() const { return mSelf; }
    [[nodiscard]] Config&             getConfig() { return mConfig; }
    [[nodiscard]] player::MusicPlayer& getPlayer() { return *mPlayer; }

    /// Persists the current config to config.json.
    void saveConfig();

    /// @return True if the mod is loaded successfully.
    bool load();

    /// @return True if the mod is enabled successfully.
    bool enable();

    /// @return True if the mod is disabled successfully.
    bool disable();

private:
    void statusWriterLoop();

    ll::mod::NativeMod&                   mSelf;
    Config                                mConfig;
    std::unique_ptr<player::MusicPlayer>  mPlayer;
    ui::GameUi                            mGui;
    std::atomic<bool>                     mStatusWriterRunning{false};
    std::thread                           mStatusWriter;
};

} // namespace levi_music
