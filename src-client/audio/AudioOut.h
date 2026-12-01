#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace levi_music::audio {

// Shared-mode WASAPI render stream (48 kHz stereo 16-bit). The fill callback is called on the audio
// thread; it must write exactly `frames` interleaved stereo frames. If the device disappears
// (unplugged, default device changed) the stream is re-opened automatically.
class AudioOut {
public:
    using FillFn = std::function<void(int16_t* stereo, size_t frames)>;

    AudioOut() = default;
    ~AudioOut() { stop(); }
    AudioOut(AudioOut const&)            = delete;
    AudioOut& operator=(AudioOut const&) = delete;

    // deviceId empty = default output. Returns an error message or "" once the stream is running.
    std::string start(std::wstring const& deviceId, FillFn fill);
    void        stop();
    bool        running() const { return mRunning.load(); }
    int         restartCount() const { return mRestarts.load(); }

private:
    std::string openAndRun(std::wstring const& deviceId, std::function<void(std::string const&)> const& report);

    std::thread       mThread;
    std::atomic<bool> mRun{false};
    std::atomic<bool> mRunning{false};
    std::atomic<int>  mRestarts{0};
    FillFn            mFill;
};

} // namespace levi_music::audio
