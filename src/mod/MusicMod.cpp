#include "mod/MusicMod.h"

#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>

#include "ll/api/Config.h"
#include "ll/api/mod/RegisterHelper.h"

namespace levi_music {

MusicMod& MusicMod::getInstance() {
    static MusicMod instance;
    return instance;
}

void MusicMod::saveConfig() {
    auto path = getSelf().getConfigDir() / "config.json";
    if (!ll::config::saveConfig(mConfig, path)) getSelf().getLogger().error("Failed to save config");
}

void MusicMod::writeLog(std::string const& line) {
    getSelf().getLogger().info("{}", line);
    std::error_code ec;
    auto            dir = getSelf().getDataDir();
    std::filesystem::create_directories(dir, ec);
    auto        path = dir / "LeviMusic.log";
    std::ofstream f(path, std::ios::app);
    if (!f) return;
    auto        now  = std::chrono::system_clock::now();
    std::time_t t    = std::chrono::system_clock::to_time_t(now);
    char        buf[32];
    std::tm     tm{};
    localtime_s(&tm, &t);
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
    f << '[' << buf << "] " << line << '\n';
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

    writeLog("Levi Music starting");
    mPlayer = std::make_unique<player::MusicPlayer>(
        mConfig,
        [this] { saveConfig(); },
        getSelf().getDataDir() / "cache",
        getSelf().getModDir(),
        [this](std::string const& line) { writeLog(line); }
    );
    if (auto err = mPlayer->start(); !err.empty()) writeLog("Audio output failed to start: " + err);

    mUi.start(this);
    writeLog("Levi Music ready. Press F8 to open the in-game player.");
    return true;
}

bool MusicMod::disable() {
    getSelf().getLogger().debug("Disabling...");
    mUi.stop();
    if (mPlayer) {
        mPlayer->shutdown();
        saveConfig();
        mPlayer.reset();
    }
    writeLog("Levi Music disabled");
    return true;
}

} // namespace levi_music

LL_REGISTER_MOD(levi_music::MusicMod, levi_music::MusicMod::getInstance());
