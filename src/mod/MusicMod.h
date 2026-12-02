#pragma once

#include <atomic>
#include <thread>

#include "Config.h"
#include "lyrics/Lyrics.h"
#include "player/MusicPlayer.h"
#include "ui/GameUi.h"
#include "ui/LyricsHud.h"
#include "ll/api/mod/NativeMod.h"

namespace levi_music {

class MusicMod {
public:
    static MusicMod& getInstance();

    MusicMod() : mSelf(*ll::mod::NativeMod::current()) {}

    [[nodiscard]] ll::mod::NativeMod& getSelf() const { return mSelf; }
    [[nodiscard]] Config& getConfig() { return mConfig; }
    [[nodiscard]] player::MusicPlayer& getPlayer() { return *mPlayer; }

    void saveConfig();
    bool load();
    bool enable();
    bool disable();

private:
    void statusWriterLoop();

    ll::mod::NativeMod& mSelf;
    Config mConfig;
    std::unique_ptr<player::MusicPlayer> mPlayer;
    lyrics::Service mLyrics;
    ui::GameUi mGui;
    ui::LyricsHud mLyricsHud;
    std::atomic<bool> mStatusWriterRunning{false};
    std::thread mStatusWriter;
};

} // namespace levi_music
