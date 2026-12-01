#include "audio/Decoder.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

#include <mfapi.h>
#include <mferror.h>
#include <propvarutil.h>

#include "audio/AudioFormat.h"

namespace levi_music::audio {

using Microsoft::WRL::ComPtr;

namespace {
std::atomic<int> gMfRefs{0};
std::string hr(char const* what, HRESULT h) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%s (0x%08lX)", what, (unsigned long)h);
    return buf;
}
} // namespace

bool Decoder::startup() {
    if (gMfRefs.fetch_add(1) == 0) {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        return SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    }
    return true;
}

void Decoder::shutdown() {
    if (gMfRefs.fetch_sub(1) == 1) MFShutdown();
}

std::string Decoder::open(std::wstring const& path) {
    close();
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); // per-thread apartment; harmless if already initialised

    ComPtr<IMFAttributes> attrs;
    MFCreateAttributes(&attrs, 1);
    HRESULT h = MFCreateSourceReaderFromURL(path.c_str(), attrs.Get(), &mReader);
    if (FAILED(h)) {
        mReader.Reset();
        return hr("cannot open audio file", h);
    }
    mReader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
    mReader->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);

    // Ask for 32-bit float PCM; the channel count and rate stay native and are converted below.
    ComPtr<IMFMediaType> want;
    MFCreateMediaType(&want);
    want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    want->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
    h = mReader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, want.Get());
    if (FAILED(h)) {
        mReader.Reset();
        return hr("no decoder for this audio format", h);
    }
    ComPtr<IMFMediaType> got;
    if (SUCCEEDED(mReader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, &got)) && got) {
        UINT32 ch = 0, rate = 0;
        if (SUCCEEDED(got->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch)) && ch) mChannels = ch;
        if (SUCCEEDED(got->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate)) && rate) mSrcRate = rate;
    }

    PROPVARIANT pv;
    PropVariantInit(&pv);
    mDurationMs = 0;
    if (SUCCEEDED(mReader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &pv)) && pv.vt == VT_UI8)
        mDurationMs = static_cast<int64_t>(pv.uhVal.QuadPart / 10000ULL);
    PropVariantClear(&pv);

    mSrc.clear();
    mPos   = 0.0;
    mEof   = false;
    mError = false;
    return {};
}

void Decoder::close() {
    mReader.Reset();
    mSrc.clear();
    mPos = 0.0;
}

bool Decoder::pullSample() {
    if (!mReader || mEof || mError) return false;
    DWORD flags = 0, streamIndex = 0;
    LONGLONG ts = 0;
    ComPtr<IMFSample> sample;
    HRESULT h = mReader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &streamIndex, &flags, &ts, &sample);
    if (FAILED(h)) {
        mError = true;
        return false;
    }
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
        mEof = true;
        return false;
    }
    if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
        ComPtr<IMFMediaType> t;
        if (SUCCEEDED(mReader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, &t)) && t) {
            UINT32 ch = 0, rate = 0;
            if (SUCCEEDED(t->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch)) && ch) mChannels = ch;
            if (SUCCEEDED(t->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate)) && rate) mSrcRate = rate;
        }
    }
    if (!sample) return true; // gap: try again

    ComPtr<IMFMediaBuffer> buf;
    if (FAILED(sample->ConvertToContiguousBuffer(&buf)) || !buf) return true;
    BYTE* data = nullptr;
    DWORD len = 0;
    if (FAILED(buf->Lock(&data, nullptr, &len))) return true;

    size_t   floats = len / sizeof(float);
    size_t   frames = floats / mChannels;
    auto const* src = reinterpret_cast<float const*>(data);

    // Drop what has been consumed so mSrc does not grow without bound.
    size_t consumed = static_cast<size_t>(mPos);
    if (consumed > 0 && consumed * 2 <= mSrc.size()) {
        mSrc.erase(mSrc.begin(), mSrc.begin() + consumed * 2);
        mPos -= (double)consumed;
    }
    size_t base = mSrc.size();
    mSrc.resize(base + frames * 2);
    for (size_t i = 0; i < frames; ++i) {
        float l, r;
        if (mChannels == 1) {
            l = r = src[i];
        } else {
            l = src[i * mChannels];
            r = src[i * mChannels + 1];
            if (mChannels >= 6) { // 5.1: fold centre and surrounds in
                float c = src[i * mChannels + 2] * 0.7071f;
                l += c + src[i * mChannels + 4] * 0.7071f;
                r += c + src[i * mChannels + 5] * 0.7071f;
                l *= 0.6f;
                r *= 0.6f;
            }
        }
        mSrc[base + i * 2]     = l;
        mSrc[base + i * 2 + 1] = r;
    }
    buf->Unlock();
    return true;
}

int64_t Decoder::read(float* out, size_t maxFrames) {
    if (!mReader) return -1;
    double const step = static_cast<double>(mSrcRate) / static_cast<double>(SampleRate);
    size_t       produced = 0;
    while (produced < maxFrames) {
        size_t idx    = static_cast<size_t>(mPos);
        size_t frames = mSrc.size() / 2;
        if (idx + 1 >= frames) {
            if (!pullSample()) break; // EOF or error
            continue;
        }
        if (mSrcRate == SampleRate) {
            out[produced * 2]     = mSrc[idx * 2];
            out[produced * 2 + 1] = mSrc[idx * 2 + 1];
        } else {
            float t = static_cast<float>(mPos - (double)idx);
            out[produced * 2]     = mSrc[idx * 2] + (mSrc[(idx + 1) * 2] - mSrc[idx * 2]) * t;
            out[produced * 2 + 1] = mSrc[idx * 2 + 1] + (mSrc[(idx + 1) * 2 + 1] - mSrc[idx * 2 + 1]) * t;
        }
        mPos += step;
        ++produced;
    }
    if (produced == 0 && mError) return -1;
    return static_cast<int64_t>(produced);
}

bool Decoder::seek(int64_t millis) {
    if (!mReader) return false;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    pv.vt             = VT_I8;
    pv.hVal.QuadPart  = std::max<int64_t>(0, millis) * 10000LL;
    HRESULT h         = mReader->SetCurrentPosition(GUID_NULL, pv);
    PropVariantClear(&pv);
    mSrc.clear();
    mPos   = 0.0;
    mEof   = false;
    mError = false;
    return SUCCEEDED(h);
}

} // namespace levi_music::audio
