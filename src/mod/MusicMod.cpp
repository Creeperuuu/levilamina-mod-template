#include "mod/MusicMod.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <thread>

#include "ll/api/Config.h"
#include "ll/api/mod/RegisterHelper.h"

namespace levi_music {

namespace fs = std::filesystem;
using json = nlohmann::json;

MusicMod& MusicMod::getInstance() {
    static MusicMod instance;
    return instance;
}

void MusicMod::saveConfig() {
    auto path = getSelf().getConfigDir() / "config.json";
    if (!ll::config::saveConfig(mConfig, path)) getSelf().getLogger().error("Failed to save config");
}

bool MusicMod::load() {
    auto& log = getSelf().getLogger();
    log.debug("Loading...");

    auto path = getSelf().getConfigDir() / "config.json";
    if (!ll::config::loadConfig(mConfig, path)) {
        log.warn("Failed to load config, writing defaults to {}", path.string());
        if (!ll::config::saveConfig(mConfig, path)) log.error("Failed to save default config");
    }
    mConfig.clamp();
    return true;
}

bool MusicMod::enable() {
    auto& log = getSelf().getLogger();
    log.debug("Enabling...");

    mPlayer = std::make_unique<player::MusicPlayer>(
        mConfig,
        [this] { saveConfig(); },
        getSelf().getDataDir() / "cache",
        [this](std::string const& line) { getSelf().getLogger().info("{}", line); }
    );
    if (auto err = mPlayer->start(); !err.empty()) log.error("Audio output: {}", err);

    mLyrics.start();

    mStatusWriterRunning = true;
    mStatusWriter = std::thread([this] { statusWriterLoop(); });

    ui::GameUi::Host host;
    host.cfg = &mConfig;
    host.player = mPlayer.get();
    host.saveConfig = [this] { saveConfig(); };
    if (!mGui.enable(ll::mod::NativeMod::current(), std::move(host)))
        log.error("Could not register the in-game UI");

    if (!mLyricsHud.enable(ll::mod::NativeMod::current(), mConfig, *mPlayer, mLyrics))
        log.error("Could not register the lyrics HUD renderer");

    log.info("Levi Music ready. Press F8 in a world to open the player.");
    log.info("Lyrics HUD position: x={}, y={}, scale={}", mConfig.lyricsHudX, mConfig.lyricsHudY, mConfig.lyricsHudScale);
    log.info("Music status file: {}", (getSelf().getDataDir() / "music_status.json").string());
    return true;
}

void MusicMod::statusWriterLoop() {
    const fs::path output = getSelf().getDataDir() / "music_status.json";
    const fs::path temp = getSelf().getDataDir() / "music_status.json.tmp";

    while (mStatusWriterRunning.load()) {
        if (mPlayer) {
            auto s = mPlayer->snapshot();
            const char* state = "idle";
            switch (s.state) {
            case player::State::Idle: state = "idle"; break;
            case player::State::Loading: state = "loading"; break;
            case player::State::Playing: state = "playing"; break;
            case player::State::Paused: state = "paused"; break;
            }

            json data = {
                {"title", s.hasCurrent ? s.current.title : ""},
                {"artist", s.hasCurrent ? s.current.author : ""},
                {"video_id", s.hasCurrent ? s.current.videoId : ""},
                {"url", s.hasCurrent && !s.current.videoId.empty()
                    ? "https://www.youtube.com/watch?v=" + s.current.videoId : ""},
                {"position_ms", s.positionMs},
                {"position", static_cast<double>(s.positionMs) / 1000.0},
                {"duration_ms", s.lengthMs},
                {"duration", static_cast<double>(s.lengthMs) / 1000.0},
                {"state", state},
                {"playing", s.state == player::State::Playing},
                {"paused", s.state == player::State::Paused},
                {"active", s.hasCurrent},
                {"message", s.status},
                {"error", s.error},
                {"updated_at_ms", std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count()}
            };

            std::error_code ec;
            {
                std::ofstream file(temp, std::ios::binary | std::ios::trunc);
                if (file) {
                    file << data.dump(2);
                    file.flush();
                }
            }
            if (fs::exists(temp, ec) && !ec) {
                fs::remove(output, ec);
                ec.clear();
                fs::rename(temp, output, ec);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
}

bool MusicMod::disable() {
    getSelf().getLogger().debug("Disabling...");
    mLyricsHud.disable();
    mGui.disable();

    if (mPlayer) mPlayer->stop();
    mStatusWriterRunning = false;
    if (mStatusWriter.joinable()) mStatusWriter.join();

    mLyrics.stop();

    if (mPlayer) {
        mPlayer->shutdown();
        saveConfig();
        mPlayer.reset();
    }
    return true;
}

} // namespace levi_music

LL_REGISTER_MOD(levi_music::MusicMod, levi_music::MusicMod::getInstance());
