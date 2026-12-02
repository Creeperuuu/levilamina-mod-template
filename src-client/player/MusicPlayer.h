#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Config.h"
#include "player/PlayerApi.h"
#include "audio/AudioOut.h"
#include "audio/Decoder.h"
#include "audio/TempoStretch.h"
#include "yt/YouTube.h"

namespace levi_music::player {

class TaskQueue {
public:
    TaskQueue() : mThread([this] { run(); }) {}
    ~TaskQueue() { stop(); }
    void post(std::function<void()> fn);
    void stop();

private:
    void                              run();
    std::mutex                        mMutex;
    std::condition_variable           mCv;
    std::deque<std::function<void()>> mTasks;
    bool                              mStop = false;
    std::thread                       mThread;
};

// Queue + playback engine: resolves YouTube tracks, downloads the audio, decodes it with
// Media Foundation, applies tempo/volume and streams it to the output device.
// All public methods are thread-safe and non-blocking.
class MusicPlayer final : public PlayerApi {
public:
    using LogFn = std::function<void(std::string const&)>;

    MusicPlayer(Config& cfg, std::function<void()> saveConfig, std::filesystem::path cacheDir, LogFn log);
    ~MusicPlayer() { shutdown(); }

    std::string start(); // opens the output device; returns an error message or ""
    void        shutdown();
    // Re-opens the output stream (after the device setting changed).
    std::string restartOutput() override;

    // Commands. `text` is a YouTube URL, a video ID or a search term.
    void play(std::string const& text) override;
    void enqueue(std::string const& text) override;
    void playTrackNow(yt::TrackInfo const& t) override;
    void enqueueTrack(yt::TrackInfo const& t) override;
    void search(std::string const& query, SearchCallback cb) override;

    void pause() override;
    void resume() override;
    void togglePause() override;
    void stop() override;
    void skip() override;
    void seek(int64_t millis) override;
    void seekRelative(int64_t deltaMillis) override;
    void setSpeed(float speed) override;
    void setVolume(int percent) override;

    bool removeQueueItem(size_t index) override;
    void clearQueue() override;
    bool moveQueueItem(size_t from, size_t to) override;
    void playQueueItem(size_t index) override;

    Snapshot                 snapshot() override;
    std::vector<std::string> debugReport();

private:
    void setStateLocked(State s) { mState = s; mAState = static_cast<int>(s); }
    void stopLocked();                                      // mMutex held
    void onTrackEnded(uint64_t gen);
    void startTrackLocked(yt::TrackInfo const& t);          // mMutex held
    void advanceLocked();                                   // mMutex held: next in queue or idle
    void loadTrack(yt::TrackInfo t, uint64_t gen, std::shared_ptr<std::atomic<bool>> cancel);
    void failTrack(uint64_t gen, std::string const& message);
    void setStatus(uint64_t gen, std::string const& s);
    void decodeLoop();
    void fill(int16_t* dst, size_t frames);
    void resolveAndAdd(std::string const& text, bool playNow);
    void log(std::string const& s) { if (mLog) mLog(s); }

    Config&                     mCfg;
    std::function<void()>       mSaveConfig;
    std::filesystem::path       mCache;
    LogFn                       mLog;

    // --- queue/state (mMutex) ---
    std::mutex                      mMutex;
    State                           mState = State::Idle;
    yt::TrackInfo                   mCurrent;
    bool                            mHasCurrent = false;
    std::deque<yt::TrackInfo>       mQueue;
    std::string                     mStatus, mError;
    int64_t                         mLengthMs = 0;
    std::atomic<uint64_t>           mGen{0};
    uint64_t                        mReqGen = 0;   // supersedes pending play()/enqueue() lookups
    std::atomic<int>                mAState{0};    // mirror of mState for the audio threads
    std::shared_ptr<std::atomic<bool>> mCancel = std::make_shared<std::atomic<bool>>(false);

    // --- audio pipeline (mAudioMutex) ---
    std::mutex                  mAudioMutex;
    std::condition_variable     mAudioCv;
    std::vector<int16_t>        mRing;          // interleaved stereo
    size_t                      mRingHead = 0, mRingCount = 0; // in samples
    audio::TempoStretch         mStretch;
    bool                        mDecoderActive = false;
    bool                        mDecoderEof    = false;
    int64_t                     mSeekRequest   = -1;
    uint64_t                    mSeekGen       = 0;
    double                      mSrcPosMs      = 0; // source position (ms) of the audio already decoded
    std::atomic<float>          mSpeed{1.0f};
    std::atomic<int>            mVolume{100};

    std::mutex                  mDecMutex; // guards mDecoder
    audio::Decoder              mDecoder;

    audio::AudioOut             mOut;
    std::thread                 mDecodeThread;
    std::atomic<bool>           mRun{false};
    TaskQueue                   mLoader; // downloads / decoding setup
    TaskQueue                   mNet;    // searches and metadata
};

} // namespace levi_music::player
