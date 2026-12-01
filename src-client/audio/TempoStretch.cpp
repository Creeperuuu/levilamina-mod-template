#include "audio/TempoStretch.h"

#include <algorithm>
#include <cmath>

namespace levi_music::audio {

void TempoStretch::clear() {
    mIn.clear();
    mOut.clear();
    mMid.clear();
    mMidValid  = false;
    mSkipFract = 0.0;
}

void TempoStretch::put(float const* stereo, size_t frames) {
    mIn.insert(mIn.end(), stereo, stereo + frames * 2);
    process();
}

size_t TempoStretch::receive(float* out, size_t maxFrames) {
    size_t n = std::min(maxFrames, mOut.size() / 2);
    std::copy(mOut.begin(), mOut.begin() + n * 2, out);
    mOut.erase(mOut.begin(), mOut.begin() + n * 2);
    return n;
}

int TempoStretch::findBestOffset() const {
    // Normalised cross-correlation between the saved overlap and candidate positions in the input.
    int    best    = 0;
    double bestVal = -1e30;
    for (int off = 0; off < Seek; ++off) {
        double dot = 0.0, energy = 1e-6;
        for (int i = 0; i < Overlap; i += 2) { // every other frame is plenty for the search
            float m = mMid[(size_t)i * 2] + mMid[(size_t)i * 2 + 1];
            float x = mIn[(size_t)(off + i) * 2] + mIn[(size_t)(off + i) * 2 + 1];
            dot += (double)m * x;
            energy += (double)x * x;
        }
        double v = dot / std::sqrt(energy);
        if (v > bestVal) {
            bestVal = v;
            best    = off;
        }
    }
    return best;
}

void TempoStretch::process() {
    size_t const needed = (size_t)(Seek + Seq);
    while (mIn.size() / 2 >= needed) {
        int off = mMidValid ? findBestOffset() : 0;

        // 1) cross-fade (or plain copy for the very first sequence)
        size_t base = mOut.size();
        mOut.resize(base + (size_t)(Seq - Overlap) * 2);
        float* dst = mOut.data() + base;
        for (int i = 0; i < Overlap; ++i) {
            float const* in = &mIn[(size_t)(off + i) * 2];
            if (mMidValid) {
                float w    = (float)i / (float)Overlap;
                dst[i * 2]     = mMid[(size_t)i * 2] * (1.0f - w) + in[0] * w;
                dst[i * 2 + 1] = mMid[(size_t)i * 2 + 1] * (1.0f - w) + in[1] * w;
            } else {
                dst[i * 2]     = in[0];
                dst[i * 2 + 1] = in[1];
            }
        }
        // 2) the middle of the sequence
        std::copy(
            mIn.begin() + (size_t)(off + Overlap) * 2, mIn.begin() + (size_t)(off + Seq - Overlap) * 2, dst + (size_t)Overlap * 2
        );
        // 3) remember the tail for the next cross-fade
        mMid.assign(mIn.begin() + (size_t)(off + Seq - Overlap) * 2, mIn.begin() + (size_t)(off + Seq) * 2);
        mMidValid = true;

        // 4) advance the input by tempo * (Seq - Overlap)
        double skip  = (double)mTempo * (double)(Seq - Overlap) + mSkipFract;
        size_t iskip = (size_t)skip;
        mSkipFract   = skip - (double)iskip;
        iskip        = std::min(iskip, mIn.size() / 2);
        mIn.erase(mIn.begin(), mIn.begin() + iskip * 2);
    }
}

} // namespace levi_music::audio
