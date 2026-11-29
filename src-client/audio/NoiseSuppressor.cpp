#include "audio/NoiseSuppressor.h"

#include <algorithm>
#include <cmath>

namespace levi_voicechat::audio {

namespace {
constexpr float HpSampleRate = 48000.0f;
constexpr float HighPassHz  = 90.0f;
constexpr float OpenSnrDb   = 9.0f;  // frame must be this far above the noise floor to count as speech
constexpr int   HoldFrames  = 8;     // 160 ms
constexpr float FloorRiseDb = 0.04f; // noise floor creeps up by this much per frame (~2 dB/s)
constexpr float MinFloorDb  = -80.0f;
constexpr float MaxFloorDb  = -35.0f; // never treat anything louder than this as "background"
} // namespace

void NoiseSuppressor::reset() {
    mX1 = mX2 = mY1 = mY2 = 0.0f;
    mFloorDb  = -60.0f;
    mHasFloor = false;
    mGain     = 1.0f;
    mHold     = 0;
}

void NoiseSuppressor::process(int16_t* pcm, size_t count, float strength) {
    if (count == 0) return;
    strength = std::clamp(strength, 0.0f, 1.0f);

    // Butterworth high-pass biquad (RBJ cookbook).
    static const float w0    = 2.0f * 3.14159265358979f * HighPassHz / HpSampleRate;
    static const float cosw  = std::cos(w0);
    static const float alpha = std::sin(w0) / (2.0f * 0.70710678f);
    static const float a0    = 1.0f + alpha;
    static const float b0    = ((1.0f + cosw) * 0.5f) / a0;
    static const float b1    = (-(1.0f + cosw)) / a0;
    static const float a1    = (-2.0f * cosw) / a0;
    static const float a2    = (1.0f - alpha) / a0;

    double sumSq = 0.0;
    for (size_t i = 0; i < count; ++i) {
        float x = static_cast<float>(pcm[i]) / 32768.0f;
        float y = b0 * x + b1 * mX1 + b0 * mX2 - a1 * mY1 - a2 * mY2;
        mX2 = mX1;
        mX1 = x;
        mY2 = mY1;
        mY1 = y;
        pcm[i] = static_cast<int16_t>(std::clamp(y * 32768.0f, -32768.0f, 32767.0f));
        sumSq += static_cast<double>(y) * static_cast<double>(y);
    }

    float rms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(count)));
    float db  = 20.0f * std::log10(std::max(rms, 1e-6f));

    // Noise floor: drops quickly to quieter frames, creeps up slowly so long speech is not learned as noise.
    if (!mHasFloor) {
        mFloorDb  = std::clamp(db, MinFloorDb, MaxFloorDb);
        mHasFloor = true;
    } else if (db < mFloorDb) {
        mFloorDb += (db - mFloorDb) * 0.3f;
    } else {
        mFloorDb += FloorRiseDb;
    }
    mFloorDb = std::clamp(mFloorDb, MinFloorDb, MaxFloorDb);

    float snr = db - mFloorDb;
    if (snr >= OpenSnrDb) mHold = HoldFrames;
    else if (mHold > 0) --mHold;

    float maxAttDb = 10.0f + 25.0f * strength;
    float targetDb = 0.0f;
    if (mHold == 0) { // gate closed: attenuate more the closer the frame is to the floor
        float t  = std::clamp(snr / OpenSnrDb, 0.0f, 1.0f);
        targetDb = -maxAttDb * (1.0f - t);
    }
    float target = std::pow(10.0f, targetDb / 20.0f);

    // Fast attack (opening), slower release (closing); ramp across the frame to avoid clicks.
    float next = target > mGain ? mGain + (target - mGain) * 0.7f : mGain + (target - mGain) * 0.25f;
    for (size_t i = 0; i < count; ++i) {
        float g = mGain + (next - mGain) * (static_cast<float>(i + 1) / static_cast<float>(count));
        pcm[i]  = static_cast<int16_t>(std::clamp(static_cast<float>(pcm[i]) * g, -32768.0f, 32767.0f));
    }
    mGain = next;
}

} // namespace levi_voicechat::audio
