#pragma once

#include <cstddef>
#include <vector>

namespace levi_music::audio {

// Time-scale modification (SOLA / overlap-add with best-overlap search): changes playback speed
// without changing pitch. Stereo interleaved float, 48 kHz.
class TempoStretch {
public:
    void   setTempo(float tempo) { mTempo = tempo < 0.25f ? 0.25f : (tempo > 4.0f ? 4.0f : tempo); }
    float  tempo() const { return mTempo; }
    void   clear();
    void   put(float const* stereo, size_t frames);
    size_t receive(float* out, size_t maxFrames);
    size_t available() const { return mOut.size() / 2; }

private:
    void  process();
    int   findBestOffset() const;

    static constexpr int Seq     = 1920; // 40 ms sequence
    static constexpr int Overlap = 384;  // 8 ms cross-fade
    static constexpr int Seek    = 720;  // 15 ms search window

    float              mTempo = 1.0f;
    std::vector<float> mIn;  // stereo interleaved
    std::vector<float> mOut; // stereo interleaved
    std::vector<float> mMid; // Overlap frames saved from the previous sequence
    bool               mMidValid  = false;
    double             mSkipFract = 0.0;
};

} // namespace levi_music::audio
