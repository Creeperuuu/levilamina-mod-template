#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace levi_voicechat::audio {

// Captures the microphone as 48 kHz mono 16-bit PCM and delivers exact 20 ms frames.
// The callback runs on the capture thread; keep it short and do not block.
class MicCapture {
public:
    using FrameCallback = std::function<void(int16_t const* samples, size_t count)>;

    MicCapture() = default;
    ~MicCapture() { stop(); }
    MicCapture(MicCapture const&)            = delete;
    MicCapture& operator=(MicCapture const&) = delete;

    // deviceId empty = default microphone. Returns an empty string on success, else an error message.
    std::string start(FrameCallback cb, std::wstring const& deviceId = {});
    void        stop();
    bool        running() const { return mRunning.load(); }

private:
    std::thread       mThread;
    std::atomic<bool> mRunning{false};
    std::atomic<bool> mStop{false};
};

} // namespace levi_voicechat::audio
