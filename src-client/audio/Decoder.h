#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <windows.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

namespace levi_music::audio {

// Decodes an audio file (AAC/MP4, MP3, WAV, ...) with Windows Media Foundation into
// 48 kHz stereo float frames. No third-party codecs needed.
class Decoder {
public:
    Decoder() = default;
    ~Decoder() { close(); }
    Decoder(Decoder const&)            = delete;
    Decoder& operator=(Decoder const&) = delete;

    // Process-wide Media Foundation init (ref counted).
    static bool startup();
    static void shutdown();

    // Returns an empty string on success, else an error message.
    std::string open(std::wstring const& path);
    void        close();
    bool        isOpen() const { return mReader != nullptr; }

    // Reads up to maxFrames interleaved stereo float frames. Returns frames read, 0 at end of stream, -1 on error.
    int64_t read(float* out, size_t maxFrames);
    bool    seek(int64_t millis);
    int64_t durationMillis() const { return mDurationMs; }

private:
    bool pullSample(); // decode the next sample into mSrc; false on EOF/error

    Microsoft::WRL::ComPtr<IMFSourceReader> mReader;
    UINT32               mChannels   = 2;
    UINT32               mSrcRate    = 48000;
    int64_t              mDurationMs = 0;
    std::vector<float>   mSrc;       // decoded, stereo interleaved at the source rate
    double               mPos        = 0.0; // fractional read position (frames) inside mSrc
    bool                 mEof        = false;
    bool                 mError      = false;
};

} // namespace levi_music::audio
