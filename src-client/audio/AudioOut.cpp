#include "audio/AudioOut.h"

#include <future>
#include <vector>

#include "audio/WasapiCommon.h"

namespace levi_music::audio {

std::string AudioOut::start(std::wstring const& deviceId, FillFn fill) {
    stop();
    mFill = std::move(fill);
    mRun  = true;

    std::promise<std::string> first;
    auto                      firstFuture = first.get_future();

    mThread = std::thread([this, deviceId, first = std::move(first)]() mutable {
        ComScope com;
        bool     reported    = false;
        bool     firstFailed = false;
        auto     report      = [&](std::string const& e) {
            if (reported) return;
            reported    = true;
            firstFailed = !e.empty();
            first.set_value(e);
        };
        while (mRun.load()) {
            openAndRun(deviceId, report);
            report("audio output closed unexpectedly"); // no-op if already reported
            if (firstFailed || !mRun.load()) break;
            // Device lost or invalidated: wait a moment, then reopen (the default device may have changed).
            mRunning = false;
            ++mRestarts;
            for (int i = 0; i < 20 && mRun.load(); ++i) Sleep(100);
        }
        mRunning = false;
    });

    std::string err = firstFuture.get();
    if (!err.empty()) {
        mRun = false;
        if (mThread.joinable()) mThread.join();
    }
    return err;
}

void AudioOut::stop() {
    mRun = false;
    if (mThread.joinable()) mThread.join();
    mRunning = false;
}

// Runs one WASAPI session until the device goes away or stop() is called.
std::string AudioOut::openAndRun(std::wstring const& deviceId, std::function<void(std::string const&)> const& report) {
    auto fail = [&](char const* msg) -> std::string {
        report(msg);
        return msg;
    };

    auto dev = openDevice(eRender, deviceId);
    if (!dev && !deviceId.empty()) dev = openDevice(eRender, {}); // saved device gone: fall back to default
    if (!dev) return fail("no audio output device found");

    ComPtr<IAudioClient> client;
    if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)client.GetAddressOf())))
        return fail("failed to activate audio client");

    WAVEFORMATEX fmt   = makePcmFormat();
    DWORD        flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 1000000, 0, &fmt, nullptr)))
        return fail("failed to initialise the output device (format not supported or device busy)");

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

    {
        BYTE* data = nullptr;
        if (SUCCEEDED(render->GetBuffer(bufferFrames, &data))) render->ReleaseBuffer(bufferFrames, AUDCLNT_BUFFERFLAGS_SILENT);
    }
    if (FAILED(client->Start())) {
        CloseHandle(event);
        return fail("failed to start playback");
    }
    mRunning = true;
    report(std::string());

    std::string end = "stopped";
    while (mRun.load()) {
        DWORD w = WaitForSingleObject(event, 200);
        if (w == WAIT_TIMEOUT) continue;
        if (w != WAIT_OBJECT_0) break;
        UINT32  padding = 0;
        HRESULT h       = client->GetCurrentPadding(&padding);
        if (FAILED(h)) {
            end = "device lost";
            break;
        }
        UINT32 avail = bufferFrames - padding;
        if (avail == 0) continue;
        BYTE* data = nullptr;
        h          = render->GetBuffer(avail, &data);
        if (FAILED(h) || !data) {
            end = "device lost";
            break;
        }
        mFill(reinterpret_cast<int16_t*>(data), avail);
        render->ReleaseBuffer(avail, 0);
    }
    client->Stop();
    CloseHandle(event);
    return end;
}

} // namespace levi_music::audio
