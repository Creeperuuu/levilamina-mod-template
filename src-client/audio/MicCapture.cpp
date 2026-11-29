#include "audio/MicCapture.h"

#include <array>
#include <future>

#include "audio/WasapiCommon.h"

namespace levi_voicechat::audio {

std::string MicCapture::start(FrameCallback cb, std::wstring const& deviceId) {
    if (mRunning.load()) return "already running";
    mStop = false;

    std::promise<std::string> ready;
    auto                      readyFuture = ready.get_future();

    mThread = std::thread([this, cb = std::move(cb), deviceId, ready = std::move(ready)]() mutable {
        ComScope com;

        auto fail = [&](char const* msg) { ready.set_value(msg); };

        auto dev = openDevice(eCapture, deviceId);
        if (!dev) return fail("microphone not found");

        ComPtr<IAudioClient> client;
        if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)client.GetAddressOf())))
            return fail("failed to activate audio client");

        WAVEFORMATEX fmt = makeVoiceFormat();
        DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
                    | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 2000000, 0, &fmt, nullptr)))
            return fail("failed to initialize capture (format not supported or device busy)");

        HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!event) return fail("failed to create event");
        if (FAILED(client->SetEventHandle(event))) {
            CloseHandle(event);
            return fail("failed to set event handle");
        }

        ComPtr<IAudioCaptureClient> capture;
        if (FAILED(client->GetService(__uuidof(IAudioCaptureClient), (void**)capture.GetAddressOf()))) {
            CloseHandle(event);
            return fail("failed to get capture service");
        }
        if (FAILED(client->Start())) {
            CloseHandle(event);
            return fail("failed to start capture");
        }

        mRunning = true;
        ready.set_value({});

        std::array<int16_t, FrameSamples> frame{};
        size_t                            filled = 0;

        while (!mStop.load()) {
            if (WaitForSingleObject(event, 100) != WAIT_OBJECT_0) continue;
            UINT32 packet = 0;
            while (SUCCEEDED(capture->GetNextPacketSize(&packet)) && packet > 0) {
                BYTE*  data   = nullptr;
                UINT32 frames = 0;
                DWORD  bflags = 0;
                if (FAILED(capture->GetBuffer(&data, &frames, &bflags, nullptr, nullptr))) break;
                bool                silent = (bflags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || data == nullptr;
                auto const*         src    = reinterpret_cast<int16_t const*>(data);
                for (UINT32 i = 0; i < frames; ++i) {
                    frame[filled++] = silent ? int16_t(0) : src[i];
                    if (filled == FrameSamples) {
                        if (cb) cb(frame.data(), FrameSamples);
                        filled = 0;
                    }
                }
                capture->ReleaseBuffer(frames);
            }
        }

        client->Stop();
        CloseHandle(event);
        mRunning = false;
    });

    std::string err = readyFuture.get();
    if (!err.empty()) {
        if (mThread.joinable()) mThread.join();
        return err;
    }
    return {};
}

void MicCapture::stop() {
    mStop = true;
    if (mThread.joinable()) mThread.join();
    mRunning = false;
}

} // namespace levi_voicechat::audio
