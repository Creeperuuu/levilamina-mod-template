#include "mod/VoiceChatMod.h"

#include <algorithm>
#include <chrono>
#include <string>

#include "audio/WasapiCommon.h"
#include "ll/api/Config.h"
#include "ll/api/mod/RegisterHelper.h"

namespace levi_voicechat {

VoiceChatMod& VoiceChatMod::getInstance() {
    static VoiceChatMod instance;
    return instance;
}

bool VoiceChatMod::load() {
    auto& log = getSelf().getLogger();
    log.debug("Loading...");

    mSession.onState([this](net::VoiceState st) { getSelf().getLogger().info("Voice chat: {}", net::toString(st)); });

    auto path = getSelf().getConfigDir() / "config.json";
    if (!ll::config::loadConfig(mConfig, path)) {
        log.warn("Failed to load config, writing defaults to {}", path.string());
        if (!ll::config::saveConfig(mConfig, path)) log.error("Failed to save default config");
    }
    return true;
}

// Copies the persisted settings into the live session settings.
void VoiceChatMod::applyConfigToSession() {
    auto& s = mSession.settings();
    s.activation       = mConfig.activation == "voice" ? static_cast<int>(voice::Activation::Voice)
                                                       : static_cast<int>(voice::Activation::PushToTalk);
    s.pttKey           = mConfig.pttKey;
    s.voiceThresholdDb = mConfig.voiceThresholdDb;
    s.micGain          = mConfig.micGain;
    s.outputVolume     = mConfig.outputVolume;
    s.noiseSuppression = mConfig.noiseSuppression;
    s.noiseStrength    = mConfig.noiseStrength;
    mSession.players().setStorage(getSelf().getConfigDir() / "player_volumes.txt");
}

// Called by the GUI after the user changed a persistent setting: write it back to config.json.
void VoiceChatMod::saveSettings() {
    auto& s                = mSession.settings();
    mConfig.activation     = s.activation.load() == static_cast<int>(voice::Activation::Voice) ? "voice" : "ptt";
    mConfig.pttKey         = s.pttKey.load();
    mConfig.voiceThresholdDb = s.voiceThresholdDb.load();
    mConfig.micGain        = s.micGain.load();
    mConfig.outputVolume   = s.outputVolume.load();
    mConfig.noiseSuppression = s.noiseSuppression.load();
    mConfig.noiseStrength  = s.noiseStrength.load();
    auto path              = getSelf().getConfigDir() / "config.json";
    if (!ll::config::saveConfig(mConfig, path)) getSelf().getLogger().error("Failed to save config");
}

std::string VoiceChatMod::connectVoice(std::string const& connection) {
    net::ConnectionInfo info;
    if (auto err = net::ConnectionInfo::fromConnectionString(connection, info); !err.empty()) return err;

    // The mic test and the voice session cannot share the microphone.
    stopMicTest();

    applyConfigToSession();

    return mSession.connect(
        info, mConfig.voiceHost, audio::utf8ToWide(mConfig.inputDevice), audio::utf8ToWide(mConfig.outputDevice)
    );
}

void VoiceChatMod::disconnectVoice() { mSession.disconnect(); }

static std::string meterBar(float db) {
    constexpr int width = 30;
    int           n     = std::clamp(static_cast<int>((db + 60.0f) / 60.0f * width), 0, width);
    return std::string(static_cast<size_t>(n), '#') + std::string(static_cast<size_t>(width - n), '-');
}

bool VoiceChatMod::enable() {
    auto& log = getSelf().getLogger();
    log.debug("Enabling...");

    for (auto const& d : audio::listAudioDevices(eCapture))
        log.info("[input]  {}{} | id: {}", d.name, d.isDefault ? " (default)" : "", audio::wideToUtf8(d.id));
    for (auto const& d : audio::listAudioDevices(eRender))
        log.info("[output] {}{} | id: {}", d.name, d.isDefault ? " (default)" : "", audio::wideToUtf8(d.id));

    ui::HudConfig hud;
    hud.enabled      = mConfig.hudEnabled;
    hud.position     = mConfig.hudPosition;
    hud.scale        = mConfig.hudScale;
    hud.showSpeakers = mConfig.hudShowSpeakers;
    mHud.start(&mSession, hud);

    applyConfigToSession(); // so the GUI shows (and edits) the saved settings before connecting
    ui::GuiConfig gui;
    gui.toggleKey = mConfig.guiKey;
    gui.muteKey   = mConfig.muteKey;
    gui.scale     = mConfig.guiScale;
    ui::GuiCallbacks cb;
    cb.settingsChanged = [this] { saveSettings(); };
    cb.connect         = [this]() -> std::string {
        if (mConfig.connection.empty()) return "No connection string in config.json (see README).";
        return connectVoice(mConfig.connection);
    };
    cb.disconnect   = [this] { disconnectVoice(); };
    cb.openChanged  = [this](bool open) { mHud.setYield(open); };
    mGui.start(&mSession, gui, std::move(cb));

    if (mConfig.autoConnect && !mConfig.connection.empty()) {
        auto err = connectVoice(mConfig.connection);
        if (!err.empty()) log.error("Voice connect: {}", err);
        else log.info("Voice chat connecting to the voice server...");
    } else if (mConfig.micTestOnStart) {
        audio::MicTest::Options opts;
        opts.inputDevice  = audio::utf8ToWide(mConfig.inputDevice);
        opts.outputDevice = audio::utf8ToWide(mConfig.outputDevice);
        opts.loopback     = mConfig.micTestLoopback;
        opts.gain         = mConfig.micGain;
        auto err          = mMicTest.start(opts);
        if (!err.empty()) {
            log.error("Mic test failed to start: {}", err);
        } else {
            if (!mMicTest.loopbackError().empty()) log.warn("Loopback disabled: {}", mMicTest.loopbackError());
            log.info("Mic test running for {}s{}", mConfig.micTestSeconds, mConfig.micTestLoopback ? " (loopback on, use headphones)" : "");
            mMeterRun    = true;
            mMeterThread = std::thread([this] { runMicTestMeter(); });
        }
    }
    return true;
}

void VoiceChatMod::runMicTestMeter() {
    auto& log   = getSelf().getLogger();
    auto  until = std::chrono::steady_clock::now() + std::chrono::seconds(std::max(1, mConfig.micTestSeconds));
    while (mMeterRun.load() && std::chrono::steady_clock::now() < until && mMicTest.running()) {
        log.info("mic [{}] rms {:.1f} dB  peak {:.1f} dB", meterBar(mMicTest.rmsDb()), mMicTest.rmsDb(), mMicTest.peakDb());
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    mMicTest.stop();
    if (mMeterRun.load()) log.info("Mic test finished");
}

void VoiceChatMod::stopMicTest() {
    mMeterRun = false;
    if (mMeterThread.joinable()) mMeterThread.join();
    mMicTest.stop();
}

bool VoiceChatMod::disable() {
    getSelf().getLogger().debug("Disabling...");
    stopMicTest();
    mGui.stop();
    disconnectVoice();
    mHud.stop();
    return true;
}

} // namespace levi_voicechat

LL_REGISTER_MOD(levi_voicechat::VoiceChatMod, levi_voicechat::VoiceChatMod::getInstance());
