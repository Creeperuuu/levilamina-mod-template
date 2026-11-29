#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "net/ConnectionInfo.h"
#include "net/Crypto.h"

namespace levi_voicechat::net {

enum class VoiceState { Disconnected, Authenticating, Validating, Connected, Failed };

char const* toString(VoiceState s);

struct SoundEvent {
    Uuid                 sender;
    std::vector<uint8_t> opus; // empty = sender stopped talking
    int64_t              sequence = 0;
    bool                 whispering = false;
    bool                 group      = false; // true for group sound packets
    float                distance   = 0.0f;
};

// UDP client for the Simple Voice Chat protocol.
class VoiceClient {
public:
    using SoundCallback = std::function<void(SoundEvent&&)>;
    using StateCallback = std::function<void(VoiceState)>;

    VoiceClient() = default;
    ~VoiceClient() { disconnect(); }
    VoiceClient(VoiceClient const&)            = delete;
    VoiceClient& operator=(VoiceClient const&) = delete;

    void onSound(SoundCallback cb) { mOnSound = std::move(cb); }
    void onState(StateCallback cb) { mOnState = std::move(cb); }

    // host: voice server host (falls back from info.voiceHost). Returns an empty string on success.
    std::string connect(ConnectionInfo const& info, std::string const& fallbackHost);
    void        disconnect();

    VoiceState state() const { return mState.load(); }
    // Empty opus payload marks the end of a transmission.
    bool sendMic(uint8_t const* opus, size_t n, bool whispering);

    ConnectionInfo const& info() const { return mInfo; }

private:
    void setState(VoiceState s);
    bool sendMessage(uint8_t type, std::vector<uint8_t> const& body);
    void recvLoop();
    void authLoop();

    ConnectionInfo           mInfo;
    AesGcm                   mCrypto;
    std::atomic<uintptr_t>   mSocket{~uintptr_t(0)};
    std::atomic<VoiceState>  mState{VoiceState::Disconnected};
    std::atomic<bool>        mRun{false};
    std::thread              mRecv;
    std::thread              mAuth;
    std::mutex               mSendMutex;
    std::vector<uint8_t>     mNonce; // from AuthenticateAck
    std::mutex               mNonceMutex;
    std::atomic<int64_t>     mLastKeepAliveMs{0};
    std::atomic<int64_t>     mMicSeq{0};
    SoundCallback            mOnSound;
    StateCallback            mOnState;
};

} // namespace levi_voicechat::net
