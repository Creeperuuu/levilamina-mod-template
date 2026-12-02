#pragma once

// Plain interface to the music player. The in-game UI only depends on this header, so it never has to
// include the Windows audio headers (WASAPI / Media Foundation) next to the Minecraft headers.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "yt/YouTube.h"

namespace levi_music::player {

enum class State { Idle, Loading, Playing, Paused };

struct Snapshot {
    State                      state      = State::Idle;
    bool                       hasCurrent = false;
    yt::TrackInfo              current;
    int64_t                    positionMs = 0;
    int64_t                    lengthMs   = 0;
    float                      speed      = 1.0f;
    int                        volume     = 100;
    std::string                status; // "Resolving...", "Downloading 42%", ...
    std::string                error;  // last error, cleared when a new track starts
    std::vector<yt::TrackInfo> queue;
    bool                       outputRunning = false;
};

// All methods are thread-safe and non-blocking.
class PlayerApi {
public:
    using SearchCallback = std::function<void(std::vector<yt::TrackInfo>, std::string error)>;

    virtual ~PlayerApi() = default;

    // `text` is a YouTube URL, a video ID or a search term.
    virtual void play(std::string const& text)    = 0;
    virtual void enqueue(std::string const& text) = 0;
    virtual void playTrackNow(yt::TrackInfo const& t)  = 0;
    virtual void enqueueTrack(yt::TrackInfo const& t)  = 0;
    virtual void search(std::string const& query, SearchCallback cb) = 0;

    virtual void pause()       = 0;
    virtual void resume()      = 0;
    virtual void togglePause() = 0;
    virtual void stop()        = 0;
    virtual void skip()        = 0;
    virtual void seek(int64_t millis)              = 0;
    virtual void seekRelative(int64_t deltaMillis) = 0;
    virtual void setSpeed(float speed)             = 0;
    virtual void setVolume(int percent)            = 0;

    virtual bool removeQueueItem(size_t index)            = 0;
    virtual void clearQueue()                             = 0;
    virtual bool moveQueueItem(size_t from, size_t to)    = 0;
    virtual void playQueueItem(size_t index)              = 0;

    virtual Snapshot snapshot() = 0;
    // Re-opens the output stream (after the device setting changed). Returns an error or "".
    virtual std::string restartOutput() = 0;
};

} // namespace levi_music::player
