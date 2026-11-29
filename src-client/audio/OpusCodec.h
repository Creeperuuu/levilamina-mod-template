#pragma once

#include <cstdint>

struct OpusEncoder;
struct OpusDecoder;

namespace levi_voicechat::audio {

class OpusEnc {
public:
    OpusEnc() = default;
    ~OpusEnc();
    OpusEnc(OpusEnc const&)            = delete;
    OpusEnc& operator=(OpusEnc const&) = delete;

    // codec: 0 VOIP, 1 AUDIO, 2 RESTRICTED_LOWDELAY (matches the server's codec setting).
    bool init(int codec, int mtuSize);
    // pcm must hold exactly FrameSamples samples. Returns the encoded size or -1 on error.
    int encode(int16_t const* pcm, uint8_t* out, int maxBytes);
    void reset();

private:
    OpusEncoder* mEnc = nullptr;
};

class OpusDec {
public:
    OpusDec() = default;
    ~OpusDec();
    OpusDec(OpusDec const&)            = delete;
    OpusDec& operator=(OpusDec const&) = delete;

    bool init();
    // Decodes one frame into out (FrameSamples samples). Returns samples or -1 on error.
    int  decode(uint8_t const* data, int len, int16_t* out);
    // Packet loss concealment for one missing frame.
    int  conceal(int16_t* out);
    void reset();

private:
    OpusDecoder* mDec = nullptr;
};

} // namespace levi_voicechat::audio
