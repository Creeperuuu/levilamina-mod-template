#include "voice/VoiceSession.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include <windows.h>

namespace levi_voicechat::voice {

static int64_t nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// True while the foreground window belongs to this (the game) process.
static bool gameFocused() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

VoiceSession::VoiceSession() {
    mClient.onSound([this](net::SoundEvent&& ev) { onSound(std::move(ev)); });
}

std::string VoiceSession::connect(
    net::ConnectionInfo const& info, std::string const& fallbackHost, std::wstring const& inputDevice,
    std::wstring const& outputDevice
) {
    disconnect();

    if (!mEncoder.init(info.codec, info.mtuSize)) return "failed to create Opus encoder";
    mNoise.reset();

    std::string err = mPlayback.start(outputDevice);
    if (!err.empty()) return "output device: " + err;

    err = mClient.connect(info, fallbackHost);
    if (!err.empty()) {
        mPlayback.stop();
        return err;
    }

    mPlayers.load();
    mActive   = true;
    mMixerRun = true;
    mMixer    = std::thread([this] { mixerLoop(); });

    err = mMic.start([this](int16_t const* s, size_t n) { onMicFrame(s, n); }, inputDevice);
    if (!err.empty()) {
        // Keep listening even if the microphone is unavailable.
        err = "microphone: " + err;
    }
    return err;
}

void VoiceSession::disconnect() {
    mActive = false;
    mMic.stop();
    if (mTransmitting.exchange(false)) mClient.sendMic(nullptr, 0, false);
    mClient.disconnect();
    mMixerRun = false;
    if (mMixer.joinable()) mMixer.join();
    mPlayback.stop();
    mPlayers.save();
    std::lock_guard<std::mutex> l(mSpeakersMutex);
    mSpeakers.clear();
}

void VoiceSession::onMicFrame(int16_t const* samples, size_t count) {
    if (count != audio::FrameSamples) return;

    float const                              gain = std::clamp(mSettings.micGain.load(), 0.0f, 4.0f);
    std::array<int16_t, audio::FrameSamples> pcm{};
    double                                   sumSq = 0.0;
    for (size_t i = 0; i < count; ++i) {
        float v = std::clamp(samples[i] * gain, -32768.0f, 32767.0f);
        pcm[i]  = static_cast<int16_t>(v);
        sumSq += double(v / 32768.0f) * double(v / 32768.0f);
    }
    // Optional noise suppression runs before the level is measured, so the meter and voice activation
    // see the cleaned signal (steady background noise no longer triggers transmission).
    if (mSettings.noiseSuppression.load()) {
        mNoise.process(pcm.data(), count, mSettings.noiseStrength.load());
        sumSq = 0.0;
        for (size_t i = 0; i < count; ++i) {
            double v = double(pcm[i]) / 32768.0;
            sumSq += v * v;
        }
    }

    float rms   = static_cast<float>(std::sqrt(sumSq / double(count)));
    float rmsDb = std::max(audio::SilenceFloorDb, 20.0f * std::log10(std::max(rms, 1e-6f)));
    mMicLevelDb = rmsDb;

    bool talk = false;
    if (!mSettings.micMuted.load() && !mSettings.deafened.load()) {
        if (mSettings.activation.load() == static_cast<int>(Activation::PushToTalk)) {
            talk = gameFocused() && (GetAsyncKeyState(mSettings.pttKey.load()) & 0x8000) != 0;
        } else {
            int64_t now = nowMs();
            if (rmsDb >= mSettings.voiceThresholdDb.load()) mHoldUntilMs = now + 300; // hangover
            talk = now < mHoldUntilMs;
        }
    }

    if (talk) {
        uint8_t out[1275];
        int     n = mEncoder.encode(pcm.data(), out, sizeof(out));
        if (n > 0) mClient.sendMic(out, static_cast<size_t>(n), false);
        mWasTalking = true;
    } else if (mWasTalking) {
        mClient.sendMic(nullptr, 0, false); // end-of-transmission marker
        mEncoder.reset();
        mWasTalking = false;
    }
    mTransmitting = talk;
}

void VoiceSession::onSound(net::SoundEvent&& ev) {
    std::lock_guard<std::mutex> l(mSpeakersMutex);
    auto&                       slot = mSpeakers[ev.sender];
    if (!slot) {
        slot = std::make_unique<Speaker>();
        if (!slot->decoder.init()) {
            mSpeakers.erase(ev.sender);
            return;
        }
    }
    Speaker& sp   = *slot;
    sp.id           = ev.sender;
    sp.lastPacketMs = nowMs();
    if (ev.opus.empty()) { // sender stopped talking; let the queue drain, then reset
        sp.decoder.reset();
        return;
    }
    std::array<int16_t, audio::FrameSamples> frame{};
    int n = sp.decoder.decode(ev.opus.data(), static_cast<int>(ev.opus.size()), frame.data());
    if (n != static_cast<int>(audio::FrameSamples)) return;
    mPlayers.markSpeaking(ev.sender, ev.group);
    sp.queue.push_back(frame);
    while (sp.queue.size() > 15) sp.queue.pop_front(); // cap latency at ~300 ms
}

void VoiceSession::mixerLoop() {
    // High resolution waitable timer for a steady 20 ms tick (Windows 10 1803+), plain Sleep fallback.
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (timer) {
        LARGE_INTEGER due;
        due.QuadPart = -200000LL; // 20 ms, relative, 100 ns units
        SetWaitableTimer(timer, &due, 20, nullptr, nullptr, FALSE);
    }

    std::array<int32_t, audio::FrameSamples> mix{};
    std::array<int16_t, audio::FrameSamples> out{};
    while (mMixerRun.load()) {
        if (timer) WaitForSingleObject(timer, 100);
        else Sleep(20);
        if (!mMixerRun.load()) break;

        mix.fill(0);
        bool any = false;
        {
            std::lock_guard<std::mutex> l(mSpeakersMutex);
            int64_t now = nowMs();
            for (auto it = mSpeakers.begin(); it != mSpeakers.end();) {
                Speaker& sp = *it->second;
                if (!sp.playing && sp.queue.size() >= 2) sp.playing = true; // small jitter buffer
                if (sp.playing) {
                    if (sp.queue.empty()) {
                        sp.playing = false;
                    } else {
                        auto const& f   = sp.queue.front();
                        float       vol = mPlayers.effectiveVolume(sp.id); // per-player volume / local mute
                        if (vol > 0.0f)
                            for (size_t i = 0; i < f.size(); ++i) mix[i] += static_cast<int32_t>(f[i] * vol);
                        sp.queue.pop_front();
                        any = true;
                    }
                }
                if (now - sp.lastPacketMs > 15000 && sp.queue.empty()) it = mSpeakers.erase(it);
                else ++it;
            }
        }
        if (!any) continue;

        float vol = mSettings.deafened.load() ? 0.0f : std::clamp(mSettings.outputVolume.load(), 0.0f, 2.0f);
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = static_cast<int16_t>(std::clamp(static_cast<float>(mix[i]) * vol, -32768.0f, 32767.0f));
        mPlayback.push(out.data(), out.size());
    }
    if (timer) CloseHandle(timer);
}

} // namespace levi_voicechat::voice
