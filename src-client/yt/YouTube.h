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
    std::string client;    // which InnerTube client produced the URL (for diagnostics)
};

// Extracts a video ID from a YouTube / YouTube Music / youtu.be / shorts URL or a bare 11-char ID.
// Returns an empty string if the text is not a recognisable video reference.
std::string parseVideoId(std::string const& text);

// Talks to YouTube's InnerTube API directly (no yt-dlp, no JVM). All calls block; run them on a worker thread.
// Each returns an empty string on success, else a human readable error.
std::string search(std::string const& query, int maxResults, std::vector<TrackInfo>& out);

// The built-in InnerTube clients, in the order they should be tried.
int         nativeClientCount();
char const* nativeClientName(int index);
// Resolves metadata and an audio stream through one specific client (cached for a few minutes).
std::string resolveWithClient(int index, std::string const& videoId, TrackInfo& info, StreamInfo& stream);
// Asks a user supplied yt-dlp.exe for a direct stream URL.
std::string resolveWithYtdlp(std::string const& exe, std::string const& videoId, StreamInfo& stream);
// Drops cached streams of a video (call after a download failed, so the next try asks YouTube again).
void forgetStreams(std::string const& videoId);

// Resolves metadata and a directly downloadable audio stream for a video.
// `ytdlpFallback` (optional path to yt-dlp.exe) is only used if native resolution fails.
std::string resolve(std::string const& videoId, std::string const& ytdlpFallback, TrackInfo& info, StreamInfo& stream);

} // namespace levi_music::yt
