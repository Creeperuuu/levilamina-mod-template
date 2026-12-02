#include "mod/MusicMod.h"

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

    ui::GameUi::Host host;
    host.cfg        = &mConfig;
    host.player     = mPlayer.get();
    host.saveConfig = [this] { saveConfig(); };
    if (!mGui.enable(ll::mod::NativeMod::current(), std::move(host))) log.error("Could not register the in-game UI");

    log.info("Levi Music ready. Press F8 in a world to open the player.");
    return true;
}

bool MusicMod::disable() {
    getSelf().getLogger().debug("Disabling...");
    mGui.disable(); // first: the UI talks to the player
    if (mPlayer) {
        mPlayer->shutdown();
        saveConfig();
        mPlayer.reset();
    }
    return true;
}

} // namespace levi_music

LL_REGISTER_MOD(levi_music::MusicMod, levi_music::MusicMod::getInstance());
