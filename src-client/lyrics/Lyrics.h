#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "yt/YouTube.h"

namespace levi_music::lyrics {

struct Word {
    std::string text;
    int64_t startMs = 0;
    int64_t endMs = 0;
};

struct Line {
    std::string text;
    int64_t startMs = 0;
    int64_t endMs = 0;
    std::vector<Word> words;
};

struct Snapshot {
    std::vector<Line> lines;
    std::string status;
    std::string trackId;
    bool loaded = false;
};

class Service {
public:
    Service() = default;
    ~Service();

    void start();
    void stop();
    void updateTrack(yt::TrackInfo const& track, int64_t durationMs, bool wordSync = false);
    Snapshot snapshot() const;

private:
    void run();

    mutable std::mutex mMutex;
    std::condition_variable mCv;
    std::thread mThread;
    std::atomic<bool> mStopping{false};
    bool mPending = false;
    uint64_t mGeneration = 0;
    yt::TrackInfo mRequestedTrack;
    int64_t mRequestedDurationMs = 0;
    bool mRequestedWordSync = false;
    std::string mTrackId;
    std::vector<Line> mLines;
    std::string mStatus = "Waiting for music";
    bool mLoaded = false;
};

} // namespace levi_music::lyrics
