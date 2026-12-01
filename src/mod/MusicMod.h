#pragma once

#include "Config.h"
#include "player/MusicPlayer.h"
#include "ui/InGameUi.h"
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

    /// Appends a line to LeviMusic.log in the mod's data directory (errors are visible even if
    /// the in-game text cannot be read).
    void writeLog(std::string const& line);

    /// @return True if the mod is loaded successfully.
    bool load();

    /// @return True if the mod is enabled successfully.
    bool enable();

    /// @return True if the mod is disabled successfully.
    bool disable();

private:
    ll::mod::NativeMod&                   mSelf;
    Config                                mConfig;
    std::unique_ptr<player::MusicPlayer>  mPlayer;
    ui::InGameUi                          mUi;
};

} // namespace levi_music
