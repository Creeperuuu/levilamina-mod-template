#include "player/MusicPlayer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#include "audio/WasapiCommon.h"
#include "net/Http.h"

namespace levi_music::player {

namespace fs = std::filesystem;
static constexpr size_t RingSeconds = 14;

// ------------------------------------------------------------------------------------------
// TaskQueue
// ------------------------------------------------------------------------------------------
void TaskQueue::post(std::function<void()> fn) {
    {
        std::lock_guard<std::mutex> l(mMutex);
        if (mStop) return;
        mTasks.push_back(std::move(fn));
    }
    mCv.notify_one();
}

void TaskQueue::stop() {
    {
        std::lock_guard<std::mutex> l(mMutex);
        mStop = true;
        mTasks.clear();
    }
    mCv.notify_all();
    if (mThread.joinable() && mThread.get_id() != std::this_thread::get_id()) mThread.join();
}

void TaskQueue::run() {
    for (;;) {
        std::function<void()> fn;
        {
            std::unique_lock<std::mutex> lk(mMutex);
            mCv.wait(lk, [&] { return mStop || !mTasks.empty(); });
            if (mStop) return;
            fn = std::move(mTasks.front());
            mTasks.pop_front();
        }
        fn();
    }
}

// ------------------------------------------------------------------------------------------
// MusicPlayer
// ------------------------------------------------------------------------------------------
MusicPlayer::MusicPlayer(Config& cfg, std::function<void()> saveConfig, fs::path cacheDir, LogFn log)
    : mCfg(cfg), mSaveConfig(std::move(saveConfig)), mCache(std::move(cacheDir)), mLog(std::move(log)) {
    mRing.assign(audio::SampleRate * audio::Channels * RingSeconds, 0);
    mSpeed  = cfg.playbackSpeed;
    mVolume = cfg.volume;
}

std::string MusicPlayer::start() {
    audio::Decoder::startup();

    // Drop cached audio older than a day.
    std::error_code ec;
    if (fs::exists(mCache, ec)) {
        auto now = fs::file_time_type::clock::now();
        for (auto const& e : fs::directory_iterator(mCache, ec)) {
            if (ec) break;
            auto t = fs::last_write_time(e.path(), ec);
            if (!ec && now - t > std::chrono::hours(24)) fs::remove(e.path(), ec);
        }
    }

    mRun          = true;
    mDecodeThread = std::thread([this] { decodeLoop(); });
    return mOut.start(audio::utf8ToWide(mCfg.outputDevice), [this](int16_t* d, size_t n) { fill(d, n); });
}

std::string MusicPlayer::restartOutput() {
    mOut.stop();
    return mOut.start(audio::utf8ToWide(mCfg.outputDevice), [this](int16_t* d, size_t n) { fill(d, n); });
}

void MusicPlayer::shutdown() {
    if (!mRun.exchange(false)) return;
    {
        std::lock_guard<std::mutex> l(mMutex);
        mCancel->store(true);
        ++mGen;
    }
    mNet.stop();
    mLoader.stop();
    mAudioCv.notify_all();
    if (mDecodeThread.joinable()) mDecodeThread.join();
    mOut.stop();
    {
        std::lock_guard<std::mutex> l(mDecMutex);
        mDecoder.close();
    }
    audio::Decoder::shutdown();
}

// ---- state helpers -------------------------------------------------------------------------
void MusicPlayer::stopLocked() {
    ++mReqGen;
    mCancel->store(true);
    mCancel = std::make_shared<std::atomic<bool>>(false);
    ++mGen;
    setStateLocked(State::Idle);
    mHasCurrent = false;
    mStatus.clear();
    mLengthMs = 0;
    std::lock_guard<std::mutex> a(mAudioMutex);
    mDecoderActive = false;
    mDecoderEof    = false;
    mRingHead = mRingCount = 0;
    mStretch.clear();
    mSeekRequest = -1;
    ++mSeekGen;
    mSrcPosMs = 0;
}

void MusicPlayer::startTrackLocked(yt::TrackInfo const& t) {
    mCancel->store(true);
    mCancel      = std::make_shared<std::atomic<bool>>(false);
    uint64_t gen = ++mGen;
    mCurrent     = t;
    mHasCurrent  = true;
    mLengthMs    = t.durationMs;
    mStatus      = "Resolving...";
    mError.clear();
    setStateLocked(State::Loading);
    {
        std::lock_guard<std::mutex> a(mAudioMutex);
        mDecoderActive = false;
        mDecoderEof    = false;
        mRingHead = mRingCount = 0;
        mStretch.clear();
        mSeekRequest = -1;
        ++mSeekGen;
        mSrcPosMs = 0;
    }
    auto cancel = mCancel;
    mLoader.post([this, t, gen, cancel] { loadTrack(t, gen, cancel); });
}

void MusicPlayer::advanceLocked() {
    if (mQueue.empty()) {
        stopLocked();
        return;
    }
    yt::TrackInfo next = mQueue.front();
    mQueue.pop_front();
    startTrackLocked(next);
}

void MusicPlayer::setStatus(uint64_t gen, std::string const& s) {
    std::lock_guard<std::mutex> l(mMutex);
    if (gen == mGen.load()) mStatus = s;
}

void MusicPlayer::failTrack(uint64_t gen, std::string const& message) {
    std::lock_guard<std::mutex> l(mMutex);
    if (gen != mGen.load()) return;
    log("Playback failed: " + message);
    bool more = mCfg.autoAdvance && !mQueue.empty();
    if (more) {
        advanceLocked();
        mError = message; // keep it visible after advancing
        return;
    }
    stopLocked();
    mError = message;
}

// ---- loading ---------------------------------------------------------------------------------
void MusicPlayer::loadTrack(yt::TrackInfo t, uint64_t gen, std::shared_ptr<std::atomic<bool>> cancel) {
    auto stale = [&] { return cancel->load() || gen != mGen.load() || !mRun.load(); };
    if (stale()) return;

    // YouTube changes how it treats each InnerTube client all the time (e.g. since 2026-08-17 every media URL of
    // the android_vr client is a 403, although its player response looks fine). So a track is attempted through
    // every client in turn: resolve -> download -> open the file. The first one that works wins, and if all of
    // them fail the error lists what each one said.
    int const nativeCount = yt::nativeClientCount();
    bool const useYtdlp   = !mCfg.ytdlpPath.empty();
    int const total       = nativeCount + (useYtdlp ? 1 : 0);

    std::string   errors;
    yt::TrackInfo info = t;
    bool          opened = false;
    std::error_code ec;

    for (int i = 0; i < total && !opened; ++i) {
        if (stale()) return;
        bool const        native = i < nativeCount;
        std::string const name   = native ? yt::nativeClientName(i) : "yt-dlp";
        auto              fail   = [&](std::string const& why) {
            log("Playback via " + name + " failed: " + why);
            if (!errors.empty()) errors += "; ";
            errors += name + ": " + why;
        };

        setStatus(gen, i == 0 ? "Resolving..." : "Resolving (" + name + ")...");
        yt::StreamInfo stream;
        yt::TrackInfo  attemptInfo = info;
        std::string    err = native ? yt::resolveWithClient(i, t.videoId, attemptInfo, stream)
                                    : yt::resolveWithYtdlp(mCfg.ytdlpPath, t.videoId, stream);
        if (stale()) return;
        if (!err.empty()) {
            fail(err);
            continue;
        }
        info = attemptInfo;
        {
            std::lock_guard<std::mutex> l(mMutex);
            if (gen != mGen.load()) return;
            mCurrent  = info;
            mLengthMs = info.durationMs;
        }

        // A complete file from an earlier attempt (same size as announced) is reused instead of downloaded again.
        fs::path path = mCache / (info.videoId + "." + (stream.extension.empty() ? "m4a" : stream.extension));
        bool     have = fs::exists(path, ec) && fs::file_size(path, ec) > 0
                && (stream.contentLength == 0 || static_cast<int64_t>(fs::file_size(path, ec)) == stream.contentLength);
        if (!have) {
            setStatus(gen, "Downloading 0%");
            int lastPct = -1;
            err = net::downloadFile(stream.url, stream.headers, path, stream.contentLength, *cancel, [&](int64_t done, int64_t size) {
                if (size <= 0) return;
                int pct = static_cast<int>(done * 100 / size);
                if (pct != lastPct) {
                    lastPct = pct;
                    setStatus(gen, "Downloading " + std::to_string(pct) + "%");
                }
            });
            if (stale()) return;
            if (!err.empty()) {
                fs::remove(path, ec);
                yt::forgetStreams(info.videoId);
                fail(err);
                continue;
            }
        }

        setStatus(gen, "Opening...");
        {
            std::lock_guard<std::mutex> d(mDecMutex);
            err = mDecoder.open(path.wstring());
        }
        if (stale()) return;
        if (!err.empty()) {
            fs::remove(path, ec);
            yt::forgetStreams(info.videoId);
            fail("cannot decode audio (" + err + ")");
            continue;
        }
        opened = true;
    }
    if (!opened) return failTrack(gen, errors.empty() ? std::string("no way to play this track") : errors);

    {
        std::lock_guard<std::mutex> l(mMutex);
        if (gen != mGen.load()) return;
        {
            std::lock_guard<std::mutex> d(mDecMutex);
            if (mDecoder.durationMillis() > 0) mLengthMs = mDecoder.durationMillis();
        }
        {
            std::lock_guard<std::mutex> a(mAudioMutex);
            mRingHead = mRingCount = 0;
            mStretch.clear();
            mStretch.setTempo(mSpeed.load());
            mDecoderActive = true;
            mDecoderEof    = false;
            mSeekRequest   = -1;
            ++mSeekGen;
            mSrcPosMs = 0;
        }
        mStatus.clear();
        setStateLocked(State::Playing);
    }
    mAudioCv.notify_all();
    log("Now playing: " + info.title + (info.author.empty() ? "" : " - " + info.author));
}

void MusicPlayer::resolveAndAdd(std::string const& text, bool playNow) {
    uint64_t req;
    {
        std::lock_guard<std::mutex> l(mMutex);
        req = mReqGen;
    }
    yt::TrackInfo t;
    std::string   err;
    std::string   id = yt::parseVideoId(text);
    if (!id.empty()) {
        yt::StreamInfo s;
        t.videoId = id;
        err       = yt::resolve(id, mCfg.ytdlpPath, t, s);
    } else {
        std::vector<yt::TrackInfo> results;
        err = yt::search(text, 1, results);
        if (err.empty()) t = results.front();
    }

    std::lock_guard<std::mutex> l(mMutex);
    if (req != mReqGen) return; // superseded by a newer command
    if (!err.empty()) {
        mError = err;
        mStatus.clear();
        if (playNow && mState == State::Loading && !mHasCurrent) setStateLocked(State::Idle);
        log("Lookup failed: " + err);
        return;
    }
    if (playNow) {
        startTrackLocked(t);
    } else {
        mQueue.push_back(t);
        if (mState == State::Idle && !mHasCurrent) advanceLocked();
    }
}

// ---- commands --------------------------------------------------------------------------------
void MusicPlayer::play(std::string const& text) {
    {
        std::lock_guard<std::mutex> l(mMutex);
        ++mReqGen;
        mError.clear();
        mStatus = "Searching...";
        if (mState == State::Idle) setStateLocked(State::Loading);
    }
    mNet.post([this, text] { resolveAndAdd(text, true); });
}

void MusicPlayer::enqueue(std::string const& text) {
    {
        std::lock_guard<std::mutex> l(mMutex);
        mError.clear();
    }
    mNet.post([this, text] { resolveAndAdd(text, false); });
}

void MusicPlayer::playTrackNow(yt::TrackInfo const& t) {
    std::lock_guard<std::mutex> l(mMutex);
    ++mReqGen;
    startTrackLocked(t);
}

void MusicPlayer::enqueueTrack(yt::TrackInfo const& t) {
    std::lock_guard<std::mutex> l(mMutex);
    mQueue.push_back(t);
    if (mState == State::Idle && !mHasCurrent) advanceLocked();
}

void MusicPlayer::search(std::string const& query, SearchCallback cb) {
    mNet.post([query, cb = std::move(cb)] {
        std::vector<yt::TrackInfo> res;
        std::string                err = yt::search(query, 15, res);
        if (cb) cb(std::move(res), err);
    });
}

void MusicPlayer::pause() {
    std::lock_guard<std::mutex> l(mMutex);
    if (mState == State::Playing) setStateLocked(State::Paused);
}

void MusicPlayer::resume() {
    std::lock_guard<std::mutex> l(mMutex);
    if (mState == State::Paused) setStateLocked(State::Playing);
}

void MusicPlayer::togglePause() {
    std::lock_guard<std::mutex> l(mMutex);
    if (mState == State::Playing) setStateLocked(State::Paused);
    else if (mState == State::Paused) setStateLocked(State::Playing);
}

void MusicPlayer::stop() {
    std::lock_guard<std::mutex> l(mMutex);
    mError.clear();
    stopLocked();
}

void MusicPlayer::skip() {
    std::lock_guard<std::mutex> l(mMutex);
    ++mReqGen;
    advanceLocked();
}

void MusicPlayer::seek(int64_t millis) {
    std::lock_guard<std::mutex> l(mMutex);
    if (mState != State::Playing && mState != State::Paused) return;
    millis = std::max<int64_t>(0, millis);
    if (mLengthMs > 0) millis = std::min(millis, mLengthMs);
    std::lock_guard<std::mutex> a(mAudioMutex);
    mSeekRequest = millis;
    ++mSeekGen;
    mRingHead = mRingCount = 0;
    mStretch.clear();
    mSrcPosMs   = static_cast<double>(millis);
    mDecoderEof = false;
    mAudioCv.notify_all();
}

void MusicPlayer::seekRelative(int64_t delta) {
    Snapshot s = snapshot();
    if (s.state != State::Playing && s.state != State::Paused) return;
    seek(s.positionMs + delta);
}

void MusicPlayer::setSpeed(float speed) {
    speed = std::clamp(speed, 0.5f, 2.0f);
    mSpeed = speed;
    {
        std::lock_guard<std::mutex> a(mAudioMutex);
        mStretch.setTempo(speed);
    }
    mCfg.playbackSpeed = speed;
}

void MusicPlayer::setVolume(int percent) {
    percent = std::clamp(percent, 0, 200);
    mVolume = percent;
    mCfg.volume = percent;
}

bool MusicPlayer::removeQueueItem(size_t index) {
    std::lock_guard<std::mutex> l(mMutex);
    if (index >= mQueue.size()) return false;
    mQueue.erase(mQueue.begin() + (ptrdiff_t)index);
    return true;
}

void MusicPlayer::clearQueue() {
    std::lock_guard<std::mutex> l(mMutex);
    mQueue.clear();
}

bool MusicPlayer::moveQueueItem(size_t from, size_t to) {
    std::lock_guard<std::mutex> l(mMutex);
    if (from >= mQueue.size() || to >= mQueue.size()) return false;
    auto item = mQueue[from];
    mQueue.erase(mQueue.begin() + (ptrdiff_t)from);
    mQueue.insert(mQueue.begin() + (ptrdiff_t)to, item);
    return true;
}

void MusicPlayer::playQueueItem(size_t index) {
    std::lock_guard<std::mutex> l(mMutex);
    if (index >= mQueue.size()) return;
    auto item = mQueue[index];
    mQueue.erase(mQueue.begin() + (ptrdiff_t)index);
    ++mReqGen;
    startTrackLocked(item);
}

Snapshot MusicPlayer::snapshot() {
    Snapshot s;
    std::lock_guard<std::mutex> l(mMutex);
    s.state      = mState;
    s.hasCurrent = mHasCurrent;
    s.current    = mCurrent;
    s.lengthMs   = mLengthMs;
    s.speed      = mSpeed.load();
    s.volume     = mVolume.load();
    s.status     = mStatus;
    s.error      = mError;
    s.queue.assign(mQueue.begin(), mQueue.end());
    s.outputRunning = mOut.running();
    {
        std::lock_guard<std::mutex> a(mAudioMutex);
        double bufferedMs = (double)(mRingCount / audio::Channels) * 1000.0 / audio::SampleRate;
        double pos        = mSrcPosMs - bufferedMs * (double)mSpeed.load();
        s.positionMs      = static_cast<int64_t>(std::max(0.0, pos));
    }
    if (s.lengthMs > 0) s.positionMs = std::min(s.positionMs, s.lengthMs);
    return s;
}

std::vector<std::string> MusicPlayer::debugReport() {
    std::vector<std::string> out;
    auto s = snapshot();
    char const* st[] = {"idle", "loading", "playing", "paused"};
    out.push_back(std::string("state: ") + st[(int)s.state] + ", queue: " + std::to_string(s.queue.size()));
    out.push_back("output: " + std::string(mOut.running() ? "running" : "NOT running") + ", restarts: " + std::to_string(mOut.restartCount()));
    {
        std::lock_guard<std::mutex> a(mAudioMutex);
        out.push_back("buffered: " + std::to_string(mRingCount / audio::Channels * 1000 / audio::SampleRate) + " ms, decoder eof: " + (mDecoderEof ? "yes" : "no"));
    }
    out.push_back("position: " + std::to_string(s.positionMs / 1000) + "s / " + std::to_string(s.lengthMs / 1000) + "s, speed " + std::to_string(s.speed));
    return out;
}

// ---- audio pipeline --------------------------------------------------------------------------
void MusicPlayer::fill(int16_t* dst, size_t frames) {
    size_t need = frames * audio::Channels;
    std::lock_guard<std::mutex> a(mAudioMutex);
    if (mAState.load() != static_cast<int>(State::Playing) || mRingCount == 0) {
        std::memset(dst, 0, need * sizeof(int16_t));
        return;
    }
    float  gain  = static_cast<float>(mVolume.load()) / 100.0f;
    size_t avail = std::min(need, mRingCount) & ~size_t(1);
    size_t cap   = mRing.size();
    for (size_t i = 0; i < avail; ++i) {
        float v = static_cast<float>(mRing[(mRingHead + i) % cap]) * gain;
        dst[i]  = static_cast<int16_t>(std::clamp(v, -32768.0f, 32767.0f));
    }
    mRingHead = (mRingHead + avail) % cap;
    mRingCount -= avail;
    if (avail < need) std::memset(dst + avail, 0, (need - avail) * sizeof(int16_t));
}

void MusicPlayer::onTrackEnded(uint64_t gen) {
    std::lock_guard<std::mutex> l(mMutex);
    if (gen != mGen.load()) return;
    if (mState != State::Playing && mState != State::Paused) return;
    log("Track finished");
    if (mCfg.autoAdvance) advanceLocked();
    else stopLocked();
}

void MusicPlayer::decodeLoop() {
    audio::Decoder::startup(); // this thread uses Media Foundation too
    constexpr size_t Chunk = 4096;
    std::vector<float> in(Chunk * 2), out(Chunk * 2);

    auto pushFrames = [&](float const* f, size_t frames) { // mAudioMutex held
        size_t cap = mRing.size();
        size_t room = (cap - mRingCount) / audio::Channels;
        frames      = std::min(frames, room);
        for (size_t i = 0; i < frames * 2; ++i) {
            float v = std::clamp(f[i], -1.0f, 1.0f) * 32767.0f;
            mRing[(mRingHead + mRingCount + i) % cap] = static_cast<int16_t>(v);
        }
        mRingCount += frames * 2;
    };

    while (mRun.load()) {
        std::unique_lock<std::mutex> lk(mAudioMutex);
        mAudioCv.wait_for(lk, std::chrono::milliseconds(15));
        if (!mRun.load()) break;
        if (!mDecoderActive) continue;

        // Finished: decoder hit EOF and everything buffered has been played.
        if (mDecoderEof && mRingCount == 0) {
            mDecoderActive = false;
            uint64_t gen   = mGen.load();
            lk.unlock();
            onTrackEnded(gen);
            continue;
        }

        int64_t  seekTo = mSeekRequest;
        mSeekRequest    = -1;
        uint64_t seekGen = mSeekGen;
        size_t   target  = static_cast<size_t>(std::clamp(mCfg.bufferSeconds, 1, 10)) * audio::SampleRate * audio::Channels;
        bool     need    = mRingCount < target && !mDecoderEof;
        if (seekTo < 0 && !need) continue;
        lk.unlock();

        int64_t n = 0;
        {
            std::lock_guard<std::mutex> d(mDecMutex);
            if (seekTo >= 0) mDecoder.seek(seekTo);
            n = mDecoder.read(in.data(), Chunk);
        }

        lk.lock();
        if (seekGen != mSeekGen || !mDecoderActive) continue; // superseded while decoding
        if (n <= 0) {
            mDecoderEof = true;
            continue;
        }
        mSrcPosMs += static_cast<double>(n) * 1000.0 / audio::SampleRate;
        float tempo = mSpeed.load();
        if (std::fabs(tempo - 1.0f) < 0.01f) {
            pushFrames(in.data(), static_cast<size_t>(n));
        } else {
            mStretch.setTempo(tempo);
            mStretch.put(in.data(), static_cast<size_t>(n));
            size_t m;
            while ((m = mStretch.receive(out.data(), Chunk)) > 0) pushFrames(out.data(), m);
        }
    }
    audio::Decoder::shutdown();
}

} // namespace levi_music::player
