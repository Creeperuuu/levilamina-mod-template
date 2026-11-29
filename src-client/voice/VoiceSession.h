#pragma once

#include <array>
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

#include "audio/AudioFormat.h"
#include "audio/AudioPlayback.h"
#include "audio/MicCapture.h"
#include "audio/NoiseSuppressor.h"
#include "audio/OpusCodec.h"
#include "net/VoiceClient.h"
#include "voice/PlayerRegistry.h"
#include "voice/VoiceSettings.h"

namespace levi_voicechat::voice {

// Ties everything together: mic -> (activation) -> Opus -> UDP, and UDP -> Opus -> mixer -> speakers.
class VoiceSession {
public:
    VoiceSession();
    ~VoiceSession() { disconnect(); }

    VoiceSettings&  settings() { return mSettings; }
    PlayerRegistry& players() { return mPlayers; }

    // Returns an empty string on success, else an error message.
    std::string connect(net::ConnectionInfo const& info, std::string const& fallbackHost,
                        std::wstring const& inputDevice, std::wstring const& outputDevice);
    void        disconnect();

    void onState(net::VoiceClient::StateCallback cb) { mClient.onState(std::move(cb)); }

    net::VoiceState state() const { return mClient.state(); }
    bool            active() const { return mActive.load(); }
    bool            transmitting() const { return mTransmitting.load(); }
    float           micLevelDb() const { return mMicLevelDb.load(); }
    net::ConnectionInfo const& connectionInfo() const { return mClient.info(); }

private:
    struct Speaker {
        net::Uuid                                                id;
        audio::OpusDec                                           decoder;
        std::deque<std::array<int16_t, audio::FrameSamples>>     queue;
        bool                                                     playing = false;
        int64_t                                                  lastPacketMs = 0;
    };

    void onMicFrame(int16_t const* samples, size_t count);
    void onSound(net::SoundEvent&& ev);
    void mixerLoop();

    VoiceSettings                  mSettings;
    PlayerRegistry                 mPlayers;
    net::VoiceClient               mClient;
    audio::MicCapture              mMic;
    audio::AudioPlayback           mPlayback;
    audio::OpusEnc                 mEncoder;
    audio::NoiseSuppressor         mNoise; // capture thread only

    std::mutex                                                mSpeakersMutex;
    std::unordered_map<net::Uuid, std::unique_ptr<Speaker>, net::UuidHash> mSpeakers;

    std::thread        mMixer;
    std::atomic<bool>  mMixerRun{false};
    std::atomic<bool>  mActive{false};
    std::atomic<bool>  mTransmitting{false};
    std::atomic<float> mMicLevelDb{-90.0f};
    int64_t            mHoldUntilMs = 0; // capture thread only
    bool               mWasTalking  = false;
};

} // namespace levi_voicechat::voice
