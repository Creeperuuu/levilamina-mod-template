#include "audio/MicTest.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "audio/AudioFormat.h"

namespace levi_voicechat::audio {

static float toDb(float linear) { return std::max(SilenceFloorDb, 20.0f * std::log10(std::max(linear, 1e-6f))); }

std::string MicTest::start(Options const& opts) {
    if (mCapture.running()) return "mic test already running";
    mGain          = std::clamp(opts.gain, 0.0f, 4.0f);
    mLoopback      = opts.loopback;
    mLoopbackError.clear();
    mPeakHold = SilenceFloorDb;
    mRmsDb    = SilenceFloorDb;
    mPeakDb   = SilenceFloorDb;

    if (opts.loopback) {
        mLoopbackError = mPlayback.start(opts.outputDevice);
        if (!mLoopbackError.empty()) mLoopback = false;
    }

    std::string err = mCapture.start([this](int16_t const* s, size_t n) { onFrame(s, n); }, opts.inputDevice);
    if (!err.empty()) {
        mPlayback.stop();
        return err;
    }
    return {};
}

void MicTest::stop() {
    mCapture.stop();
    mPlayback.stop();
    mRmsDb  = SilenceFloorDb;
    mPeakDb = SilenceFloorDb;
}

void MicTest::setGain(float g) { mGain = std::clamp(g, 0.0f, 4.0f); }

void MicTest::onFrame(int16_t const* samples, size_t count) {
    float const gain = mGain.load();
    std::array<int16_t, FrameSamples> out{};
    double sumSq = 0.0;
    float  peak  = 0.0f;
    size_t n     = std::min(count, out.size());
    for (size_t i = 0; i < n; ++i) {
        float v = std::clamp(samples[i] * gain, -32768.0f, 32767.0f);
        out[i]  = static_cast<int16_t>(v);
        float a = std::fabs(v) / 32768.0f;
        sumSq += double(a) * a;
        peak = std::max(peak, a);
    }
    float rms = n ? static_cast<float>(std::sqrt(sumSq / double(n))) : 0.0f;

    mRmsDb = toDb(rms);
    mPeakHold = std::max(toDb(peak), mPeakHold - 0.6f); // ~30 dB/s fall-off at 50 frames/s
    mPeakDb   = mPeakHold;

    if (mLoopback.load()) mPlayback.push(out.data(), n);
}

} // namespace levi_voicechat::audio
