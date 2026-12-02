#include "lyrics/Lyrics.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <utility>

#include <nlohmann/json.hpp>

#include "net/Http.h"

namespace levi_music::lyrics {
namespace {

using json = nlohmann::json;

std::string encodeQuery(std::string const& value) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size() * 3);
    for (unsigned char c : value) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0x0F]);
        }
    }
    return out;
}

std::pair<std::string, std::string> cleanMetadata(yt::TrackInfo const& track) {
    std::string title = track.title;
    std::string artist = track.author;

    auto trim = [](std::string& s) {
        auto first = s.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) { s.clear(); return; }
        auto last = s.find_last_not_of(" \t\r\n");
        s = s.substr(first, last - first + 1);
    };
    trim(title);
    trim(artist);

    auto lower = title;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (auto const& suffix : {std::string(" (official video)"), std::string(" (official music video)"),
                               std::string(" (official audio)"), std::string(" (visualizer)"),
                               std::string(" (fan video)"), std::string(" (lyrics)"),
                               std::string(" (lyric video)")}) {
        if (lower.size() >= suffix.size() &&
            lower.compare(lower.size() - suffix.size(), suffix.size(), suffix) == 0) {
            title.resize(title.size() - suffix.size());
            trim(title);
            break;
        }
    }

    auto separator = title.find(" - ");
    if (separator != std::string::npos && separator > 0 && separator + 3 < title.size()) {
        artist = title.substr(0, separator);
        title = title.substr(separator + 3);
        trim(artist);
        trim(title);
    }
    return {artist, title};
}

std::vector<Line> parseLines(std::string const& body) {
    json root = json::parse(body);
    if (!root.contains("lines") || !root["lines"].is_array()) return {};

    std::vector<Line> result;
    for (auto const& item : root["lines"]) {
        if (!item.is_object() || !item.contains("text") || !item["text"].is_string() ||
            !item.contains("start") || !item["start"].is_number() ||
            !item.contains("end") || !item["end"].is_number()) continue;

        Line line;
        line.text = item["text"].get<std::string>();
        line.startMs = item["start"].get<int64_t>();
        line.endMs = item["end"].get<int64_t>();

        if (item.contains("words") && item["words"].is_array()) {
            for (auto const& w : item["words"]) {
                if (!w.is_object() || !w.contains("text") || !w["text"].is_string() ||
                    !w.contains("start") || !w["start"].is_number() ||
                    !w.contains("end") || !w["end"].is_number()) continue;
                line.words.push_back({
                    w["text"].get<std::string>(),
                    w["start"].get<int64_t>(),
                    w["end"].get<int64_t>()
                });
            }
        }
        result.push_back(std::move(line));
    }

    std::sort(result.begin(), result.end(), [](Line const& a, Line const& b) {
        return a.startMs < b.startMs;
    });
    return result;
}

} // namespace

Service::~Service() { stop(); }

void Service::start() {
    if (mThread.joinable()) return;
    mStopping.store(false);
    mThread = std::thread([this] { run(); });
}

void Service::stop() {
    mStopping.store(true);
    mCv.notify_all();
    if (mThread.joinable() && mThread.get_id() != std::this_thread::get_id()) mThread.join();
}

void Service::updateTrack(yt::TrackInfo const& track, int64_t durationMs, bool wordSync) {
    std::string id = (!track.videoId.empty() ? track.videoId : track.title + "|" + track.author) + (wordSync ? "|word" : "|line");
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (id == mTrackId) return;
        mTrackId = std::move(id);
        mRequestedTrack = track;
        mRequestedDurationMs = durationMs > 0 ? durationMs : track.durationMs;
        mRequestedWordSync = wordSync;
        ++mGeneration;
        mLines.clear();
        mLoaded = false;
        mStatus = "Loading lyrics...";
        mPending = true;
    }
    mCv.notify_one();
}

Snapshot Service::snapshot() const {
    std::lock_guard<std::mutex> lock(mMutex);
    return {mLines, mStatus, mTrackId, mLoaded};
}

void Service::run() {
    while (!mStopping.load()) {
        yt::TrackInfo track;
        int64_t durationMs = 0;
        uint64_t generation = 0;
        bool wordSync = false;
        {
            std::unique_lock<std::mutex> lock(mMutex);
            mCv.wait(lock, [this] { return mStopping.load() || mPending; });
            if (mStopping.load()) return;
            track = mRequestedTrack;
            durationMs = mRequestedDurationMs;
            generation = mGeneration;
            wordSync = mRequestedWordSync;
            mPending = false;
        }

        auto [artist, title] = cleanMetadata(track);
        if (artist.empty() || title.empty()) {
            std::lock_guard<std::mutex> lock(mMutex);
            if (generation == mGeneration) mStatus = "Missing track metadata";
            continue;
        }

        std::string url = "https://api.lrcmux.dev/get?artist=" + encodeQuery(artist) +
            "&title=" + encodeQuery(title) +
            "&duration=" + std::to_string(std::max<int64_t>(0, (durationMs + 500) / 1000)) +
            "&format=json" + (wordSync ? "&level=word" : "") + "&strict=false";

        bool retry = true;
        while (retry && !mStopping.load()) {
            auto response = net::httpGet(url, {}, &mStopping);
            std::vector<Line> parsed;
            std::string status;
            if (response.ok()) {
                try {
                    parsed = parseLines(response.body);
                    if (parsed.empty()) status = "No lyrics found";
                } catch (std::exception const& e) {
                    status = std::string("Lyrics parse error: ") + e.what();
                }
            } else {
                status = response.error.empty()
                    ? "Lyrics HTTP " + std::to_string(response.status)
                    : response.error;
            }

            {
                std::lock_guard<std::mutex> lock(mMutex);
                if (generation != mGeneration) break;
                if (!parsed.empty()) {
                    mLines = std::move(parsed);
                    mLoaded = true;
                    mStatus = "Lyrics loaded";
                    retry = false;
                } else {
                    mLoaded = false;
                    mStatus = status.empty() ? "Lyrics unavailable" : status;
                }
            }

            if (!retry || mStopping.load()) break;
            std::unique_lock<std::mutex> lock(mMutex);
            mCv.wait_for(lock, std::chrono::seconds(15), [this, generation] {
                return mStopping.load() || mGeneration != generation || mPending;
            });
            if (mStopping.load() || mGeneration != generation) break;
        }
    }
}

} // namespace levi_music::lyrics
