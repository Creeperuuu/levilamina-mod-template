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

std::string VoiceChatMod::connectVoice(std::string const& connection) {
    net::ConnectionInfo info;
    if (auto err = net::ConnectionInfo::fromConnectionString(connection, info); !err.empty()) return err;

    // The mic test and the voice session cannot share the microphone.
    stopMicTest();

    auto& s = mSession.settings();
    s.activation       = mConfig.activation == "voice" ? static_cast<int>(voice::Activation::Voice)
                                                       : static_cast<int>(voice::Activation::PushToTalk);
    s.pttKey           = mConfig.pttKey;
    s.voiceThresholdDb = mConfig.voiceThresholdDb;
    s.micGain          = mConfig.micGain;
    s.outputVolume     = mConfig.outputVolume;
    mSession.players().setStorage(getSelf().getConfigDir() / "player_volumes.txt");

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
    disconnectVoice();
    mHud.stop();
    return true;
}

} // namespace levi_voicechat

LL_REGISTER_MOD(levi_voicechat::VoiceChatMod, levi_voicechat::VoiceChatMod::getInstance());
