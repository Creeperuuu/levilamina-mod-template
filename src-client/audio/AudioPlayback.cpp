#include "audio/AudioPlayback.h"

#include <future>

#include "audio/WasapiCommon.h"

namespace levi_voicechat::audio {

static constexpr size_t MaxBufferedSamples = SampleRate / 5; // 200 ms

std::string AudioPlayback::start(std::wstring const& deviceId) {
    if (mRunning.load()) return "already running";
    mStop = false;
    {
        std::lock_guard lock(mMutex);
        mRing.clear();
    }

    std::promise<std::string> ready;
    auto                      readyFuture = ready.get_future();

    mThread = std::thread([this, deviceId, ready = std::move(ready)]() mutable {
        ComScope com;

        auto fail = [&](char const* msg) { ready.set_value(msg); };

        auto dev = openDevice(eRender, deviceId);
        if (!dev) return fail("output device not found");

        ComPtr<IAudioClient> client;
        if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)client.GetAddressOf())))
            return fail("failed to activate audio client");

        WAVEFORMATEX fmt = makeVoiceFormat();
        DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
                    | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 1000000, 0, &fmt, nullptr)))
            return fail("failed to initialize playback (format not supported or device busy)");

        UINT32 bufferFrames = 0;
        client->GetBufferSize(&bufferFrames);

        HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!event) return fail("failed to create event");
        if (FAILED(client->SetEventHandle(event))) {
            CloseHandle(event);
            return fail("failed to set event handle");
        }

        ComPtr<IAudioRenderClient> render;
        if (FAILED(client->GetService(__uuidof(IAudioRenderClient), (void**)render.GetAddressOf()))) {
            CloseHandle(event);
            return fail("failed to get render service");
        }

        // Pre-fill with silence so the first callback has data.
        {
            BYTE* data = nullptr;
            if (SUCCEEDED(render->GetBuffer(bufferFrames, &data))) render->ReleaseBuffer(bufferFrames, AUDCLNT_BUFFERFLAGS_SILENT);
        }
        if (FAILED(client->Start())) {
            CloseHandle(event);
            return fail("failed to start playback");
        }

        mRunning = true;
        ready.set_value({});

        while (!mStop.load()) {
            if (WaitForSingleObject(event, 100) != WAIT_OBJECT_0) continue;
            UINT32 padding = 0;
            if (FAILED(client->GetCurrentPadding(&padding))) continue;
            UINT32 avail = bufferFrames - padding;
            if (avail == 0) continue;
            BYTE* data = nullptr;
            if (FAILED(render->GetBuffer(avail, &data)) || !data) continue;
            auto* dst = reinterpret_cast<int16_t*>(data);
            {
                std::lock_guard lock(mMutex);
                for (UINT32 i = 0; i < avail; ++i) {
                    if (mRing.empty()) {
                        dst[i] = 0;
                    } else {
                        dst[i] = mRing.front();
                        mRing.pop_front();
                    }
                }
            }
            render->ReleaseBuffer(avail, 0);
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

void AudioPlayback::stop() {
    mStop = true;
    if (mThread.joinable()) mThread.join();
    mRunning = false;
}

void AudioPlayback::push(int16_t const* samples, size_t count) {
    if (!mRunning.load()) return;
    std::lock_guard lock(mMutex);
    mRing.insert(mRing.end(), samples, samples + count);
    if (mRing.size() > MaxBufferedSamples) mRing.erase(mRing.begin(), mRing.begin() + (mRing.size() - MaxBufferedSamples));
}

} // namespace levi_voicechat::audio
