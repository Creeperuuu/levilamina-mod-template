#pragma once

#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace levi_voicechat::audio {

// Plays 48 kHz mono 16-bit PCM through a render device. push() is thread-safe.
// This is also the output path remote players' voices will use later.
class AudioPlayback {
public:
    AudioPlayback() = default;
    ~AudioPlayback() { stop(); }
    AudioPlayback(AudioPlayback const&)            = delete;
    AudioPlayback& operator=(AudioPlayback const&) = delete;

    // deviceId empty = default output. Returns an empty string on success, else an error message.
    std::string start(std::wstring const& deviceId = {});
    void        stop();
    bool        running() const { return mRunning.load(); }

    // Queue samples. Oldest samples are dropped if more than ~200 ms is buffered.
    void push(int16_t const* samples, size_t count);

private:
    std::thread          mThread;
    std::atomic<bool>    mRunning{false};
    std::atomic<bool>    mStop{false};
    std::mutex           mMutex;
    std::deque<int16_t>  mRing;
};

} // namespace levi_voicechat::audio
