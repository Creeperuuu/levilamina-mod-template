#pragma once

#include <cstddef>
#include <cstdint>

namespace levi_voicechat::audio {

// Lightweight, dependency-free microphone clean-up for 48 kHz mono frames (20 ms = 960 samples):
//   1. 2nd-order high-pass (~90 Hz) removes rumble, handling noise and DC offset.
//   2. Adaptive downward expander: tracks the background noise floor and attenuates frames that are
//      not clearly above it (fans, hiss, keyboard hum between words). Speech opens the gate instantly,
//      with a short hold so word endings are not clipped.
// This is a gate/expander, not a spectral denoiser: noise that is present *while* you speak is kept.
// Call process() from one thread only.
class NoiseSuppressor {
public:
    void reset();
    // strength 0..1 sets the maximum attenuation (about 10 dB .. 35 dB).
    void process(int16_t* pcm, size_t count, float strength);

private:
    // high-pass state
    float mX1 = 0, mX2 = 0, mY1 = 0, mY2 = 0;
    // expander state
    float mFloorDb  = -60.0f;
    bool  mHasFloor = false;
    float mGain     = 1.0f; // linear gain applied at the end of the previous frame
    int   mHold     = 0;    // frames the gate stays open after the last speech frame
};

} // namespace levi_voicechat::audio
