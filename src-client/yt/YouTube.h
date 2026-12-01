#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace levi_music::yt {

struct TrackInfo {
    std::string videoId;
    std::string title;
    std::string author;
    int64_t     durationMs = 0;
};

struct StreamInfo {
    std::string url;
    std::string mimeType;  // e.g. audio/mp4; codecs="mp4a.40.2"
    std::string headers;   // request headers the CDN expects (User-Agent etc.)
    int64_t     contentLength = 0;
    std::string extension; // "m4a" or "mp4"
};

// Extracts a video ID from a YouTube / YouTube Music / youtu.be / shorts URL or a bare 11-char ID.
// Returns an empty string if the text is not a recognisable video reference.
std::string parseVideoId(std::string const& text);

// Resolves metadata and a directly downloadable audio stream for a video. yt-dlp is used first
// (it is kept working against YouTube's churn), the built-in InnerTube client profiles are the
// fallback. `ytdlpCfg` is the configured yt-dlp.exe path (empty = auto-detect next to the mod
// DLL, then PATH); `modDir` is the mod directory that may bundle yt-dlp.exe.
// All calls block; run them on a worker thread. Each returns an empty string on success.
std::string resolve(
    std::string const& videoId, std::string const& ytdlpCfg, std::string const& modDir, TrackInfo& info, StreamInfo& stream
);

// Search: the fast InnerTube WEB client first, yt-dlp (flat playlist) as the fallback when it
// breaks. Returns an empty string on success, else a human readable error.
std::string search(
    std::string const& query, int maxResults, std::string const& ytdlpCfg, std::string const& modDir, std::vector<TrackInfo>& out
);

// Resolves the given tracks in the background and caches their stream URLs, so playing them
// later starts instantly instead of waiting for another yt-dlp run. Fire-and-forget: returns
// immediately, runs at most one prefetch at a time and skips tracks that are already cached.
void prefetch(std::vector<TrackInfo> tracks, std::string const& ytdlpCfg, std::string const& modDir);

} // namespace levi_music::yt
