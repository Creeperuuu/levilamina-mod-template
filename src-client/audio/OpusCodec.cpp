#include "audio/OpusCodec.h"

// The libopus package installs its headers either flat or under opus/, depending on the build.
#if __has_include(<opus/opus.h>)
#include <opus/opus.h>
#else
#include <opus.h>
#endif

#include "audio/AudioFormat.h"

namespace levi_voicechat::audio {

OpusEnc::~OpusEnc() {
    if (mEnc) opus_encoder_destroy(mEnc);
}

bool OpusEnc::init(int codec, int /*mtuSize*/) {
    int app = OPUS_APPLICATION_VOIP;
    if (codec == 1) app = OPUS_APPLICATION_AUDIO;
    else if (codec == 2) app = OPUS_APPLICATION_RESTRICTED_LOWDELAY;
    int err = 0;
    mEnc    = opus_encoder_create(static_cast<opus_int32>(SampleRate), 1, app, &err);
    if (err != OPUS_OK || !mEnc) {
        mEnc = nullptr;
        return false;
    }
    opus_encoder_ctl(mEnc, OPUS_SET_BITRATE(32000));
    opus_encoder_ctl(mEnc, OPUS_SET_COMPLEXITY(5));
    opus_encoder_ctl(mEnc, OPUS_SET_INBAND_FEC(1));
    opus_encoder_ctl(mEnc, OPUS_SET_PACKET_LOSS_PERC(5));
    return true;
}

int OpusEnc::encode(int16_t const* pcm, uint8_t* out, int maxBytes) {
    if (!mEnc) return -1;
    int n = opus_encode(mEnc, pcm, static_cast<int>(FrameSamples), out, maxBytes);
    return n < 0 ? -1 : n;
}

void OpusEnc::reset() {
    if (mEnc) opus_encoder_ctl(mEnc, OPUS_RESET_STATE);
}

OpusDec::~OpusDec() {
    if (mDec) opus_decoder_destroy(mDec);
}

bool OpusDec::init() {
    int err = 0;
    mDec    = opus_decoder_create(static_cast<opus_int32>(SampleRate), 1, &err);
    if (err != OPUS_OK || !mDec) {
        mDec = nullptr;
        return false;
    }
    return true;
}

int OpusDec::decode(uint8_t const* data, int len, int16_t* out) {
    if (!mDec) return -1;
    int n = opus_decode(mDec, data, len, out, static_cast<int>(FrameSamples), 0);
    return n < 0 ? -1 : n;
}

int OpusDec::conceal(int16_t* out) {
    if (!mDec) return -1;
    int n = opus_decode(mDec, nullptr, 0, out, static_cast<int>(FrameSamples), 0);
    return n < 0 ? -1 : n;
}

void OpusDec::reset() {
    if (mDec) opus_decoder_ctl(mDec, OPUS_RESET_STATE);
}

} // namespace levi_voicechat::audio
