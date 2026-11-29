#pragma once

#include <atomic>
#include <string>

#include "audio/AudioPlayback.h"
#include "audio/MicCapture.h"

namespace levi_voicechat::audio {

// Realtime microphone test: live level meter (RMS / peak-hold in dBFS) with optional
// loopback so you can hear yourself. Gain and loopback can be changed while running.
class MicTest {
public:
    struct Options {
        std::wstring inputDevice;  // empty = default
        std::wstring outputDevice; // empty = default
        bool         loopback = true;
        float        gain     = 1.0f; // linear, clamped to [0, 4]
    };

    ~MicTest() { stop(); }

    // Returns an empty string on success, else an error message.
    // If only the output device fails, the meter still works and loopbackError() is set.
    std::string start(Options const& opts);
    void        stop();
    bool        running() const { return mCapture.running(); }

    float rmsDb() const { return mRmsDb.load(); }
    float peakDb() const { return mPeakDb.load(); }

    void setGain(float g);
    void setLoopback(bool on) { mLoopback = on; }

    std::string const& loopbackError() const { return mLoopbackError; }

private:
    void onFrame(int16_t const* samples, size_t count);

    MicCapture        mCapture;
    AudioPlayback     mPlayback;
    std::atomic<float> mRmsDb{-90.0f};
    std::atomic<float> mPeakDb{-90.0f};
    std::atomic<float> mGain{1.0f};
    std::atomic<bool>  mLoopback{true};
    float              mPeakHold = -90.0f; // capture thread only
    std::string        mLoopbackError;
};

} // namespace levi_voicechat::audio
