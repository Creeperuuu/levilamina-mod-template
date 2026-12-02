#include "yt/YouTube.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <chrono>
#include <map>
#include <mutex>

#include <nlohmann/json.hpp>

#include <windows.h>

#include "net/Http.h"

namespace levi_music::yt {

using nlohmann::json;

namespace {

bool isIdChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-'; }
bool isVideoId(std::string const& s) {
    return s.size() == 11 && std::all_of(s.begin(), s.end(), isIdChar);
}

std::string takeId(std::string const& s, size_t pos) {
    std::string id;
    while (pos < s.size() && isIdChar(s[pos]) && id.size() < 11) id.push_back(s[pos++]);
    return isVideoId(id) ? id : std::string();
}

int64_t parseClock(std::string const& t) { // "3:45", "1:02:03"
    int64_t total = 0, cur = 0;
    bool    any = false;
    for (char c : t) {
        if (c >= '0' && c <= '9') {
            cur = cur * 10 + (c - '0');
            any = true;
        } else if (c == ':') {
            total = total * 60 + cur;
            cur   = 0;
        }
    }
    if (!any) return 0;
    return (total * 60 + cur) * 1000;
}

std::string runsText(json const& node) {
    if (node.is_object()) {
        if (node.contains("simpleText") && node["simpleText"].is_string()) return node["simpleText"].get<std::string>();
        if (node.contains("runs") && node["runs"].is_array()) {
            std::string s;
            for (auto const& r : node["runs"])
                if (r.contains("text") && r["text"].is_string()) s += r["text"].get<std::string>();
            return s;
        }
    }
    return {};
}

void collectVideoRenderers(json const& node, std::vector<json const*>& out) {
    if (node.is_object()) {
        for (auto it = node.begin(); it != node.end(); ++it) {
            if (it.key() == "videoRenderer" && it.value().is_object()) out.push_back(&it.value());
            else collectVideoRenderers(it.value(), out);
        }
    } else if (node.is_array()) {
        for (auto const& v : node) collectVideoRenderers(v, out);
    }
}

struct ClientProfile {
    char const* name;
    char const* clientId;      // X-YouTube-Client-Name
    char const* clientVersion;
    char const* userAgent;
    char const* contextJson;   // the "client" object (without hl/gl)
    char const* thirdPartyJson; // optional "thirdParty" object (embedded player), or nullptr
};

// Clients that hand out directly downloadable URLs without signature deciphering, tried in this order.
// The definitions follow yt-dlp's (yt_dlp/extractor/youtube/_base.py).
//
// NOTE: "ANDROID_VR" is intentionally gone. Since 2026-08-17 YouTube answers every media request of that
// client with HTTP 403 (yt-dlp#17456), even though the player API still returns a normal looking response.
// "VISIONOS" is yt-dlp's default when no JavaScript runtime is available, and needs no PO token.
constexpr char const* SafariUa =
    "Mozilla/5.0 (Macintosh; Intel Mac OS X 15_7_3) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.0 Safari/605.1.15";

ClientProfile const Profiles[] = {
    {"VISIONOS", "101", "1.02", SafariUa,
     R"({"clientName":"VISIONOS","clientVersion":"1.02","deviceMake":"Apple","deviceModel":"RealityDevice17,1","osName":"visionOS","osVersion":"26.5.23O471"})",
     nullptr},
    {"ANDROID", "3", "21.26.364", "com.google.android.youtube/21.26.364 (Linux; U; Android 11) gzip",
     R"({"clientName":"ANDROID","clientVersion":"21.26.364","androidSdkVersion":30,"osName":"Android","osVersion":"11"})",
     nullptr},
    // Only serves the muxed 360p MP4 (itag 18); its audio track is extracted by the decoder.
    {"WEB_EMBEDDED", "56", "2.20260708.00.00",
     "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/15.5 Safari/605.1.15,gzip(gfe)",
     R"({"clientName":"WEB_EMBEDDED_PLAYER","clientVersion":"2.20260708.00.00"})",
     R"({"embedUrl":"https://www.reddit.com/"})"},
};
constexpr int ProfileCount = static_cast<int>(sizeof(Profiles) / sizeof(Profiles[0]));

struct Cached {
    TrackInfo  info;
    StreamInfo stream;
    std::chrono::steady_clock::time_point at;
};
std::mutex               gCacheMutex;
std::map<std::string, Cached> gCache;

std::string requestPlayer(ClientProfile const& p, std::string const& videoId, TrackInfo& info, StreamInfo& stream) {
    json ctx = json::parse(p.contextJson);
    ctx["hl"] = "en";
    ctx["gl"] = "US";
    ctx["userAgent"] = p.userAgent;
    json context = {{"client", ctx}};
    if (p.thirdPartyJson) context["thirdParty"] = json::parse(p.thirdPartyJson);
    json body = {
        {"context", context},
        {"videoId", videoId},
        {"playbackContext", {{"contentPlaybackContext", {{"html5Preference", "HTML5_PREF_WANTS"}}}}},
        {"contentCheckOk", true},
        {"racyCheckOk", true},
    };
    std::string headers = std::string("Content-Type: application/json\r\nUser-Agent: ") + p.userAgent
                        + "\r\nX-YouTube-Client-Name: " + p.clientId + "\r\nX-YouTube-Client-Version: " + p.clientVersion
                        + "\r\nOrigin: https://www.youtube.com\r\n";
    auto r = net::httpPost("https://www.youtube.com/youtubei/v1/player?prettyPrint=false", headers, body.dump());
    if (!r.error.empty()) return r.error;
    if (!r.ok()) return "YouTube returned HTTP " + std::to_string(r.status);

    json j = json::parse(r.body, nullptr, false);
    if (j.is_discarded()) return "YouTube sent an unreadable response";

    if (j.contains("playabilityStatus")) {
        auto const& ps = j["playabilityStatus"];
        std::string status = ps.value("status", "");
        if (status != "OK") {
            std::string reason = ps.value("reason", status);
            return std::string(p.name) + ": " + reason;
        }
    }
    if (j.contains("videoDetails")) {
        auto const& vd = j["videoDetails"];
        info.videoId   = videoId;
        info.title     = vd.value("title", info.title);
        info.author    = vd.value("author", info.author);
        try {
            info.durationMs = std::stoll(vd.value("lengthSeconds", "0")) * 1000;
        } catch (...) {}
    }
    if (!j.contains("streamingData")) return std::string(p.name) + ": no streaming data";
    auto const& sd = j["streamingData"];

    // Media Foundation (Windows' built-in decoder) can read AAC in MP4: prefer audio-only itag 140,
    // fall back to any audio/mp4, then to a muxed MP4 (audio is extracted by the decoder).
    json const* best     = nullptr;
    int         bestRank = 0;
    auto        consider = [&](json const& f, bool muxed) {
        if (!f.contains("url") || !f["url"].is_string()) return;
        std::string mime = f.value("mimeType", "");
        int         rank = 0;
        if (!muxed) {
            if (mime.rfind("audio/mp4", 0) != 0) return;
            rank = f.value("itag", 0) == 140 ? 3 : 2;
        } else {
            if (mime.rfind("video/mp4", 0) != 0 || mime.find("mp4a") == std::string::npos) return;
            rank = 1;
        }
        if (rank > bestRank) {
            bestRank = rank;
            best     = &f;
        }
    };
    if (sd.contains("adaptiveFormats"))
        for (auto const& f : sd["adaptiveFormats"]) consider(f, false);
    if (!best && sd.contains("formats"))
        for (auto const& f : sd["formats"]) consider(f, true);
    if (!best) return std::string(p.name) + ": no downloadable audio stream (formats need ciphering or PO token)";

    stream.url      = (*best)["url"].get<std::string>();
    stream.mimeType = best->value("mimeType", "");
    stream.client   = p.name;
    stream.headers  = std::string("User-Agent: ") + p.userAgent
                    + "\r\nAccept: */*\r\nAccept-Language: en-us,en;q=0.5\r\nSec-Fetch-Mode: navigate\r\n";
    stream.extension = bestRank == 1 ? "mp4" : "m4a";
    try {
        stream.contentLength = std::stoll(best->value("contentLength", "0"));
    } catch (...) {
        stream.contentLength = 0;
    }
    return {};
}

// Optional fallback: ask yt-dlp for a direct URL (only if the user configured a path).
std::string ytdlpResolve(std::string const& exe, std::string const& videoId, StreamInfo& stream) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE              rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return "pipe failed";
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    std::string cmd = "\"" + exe + "\" -f \"bestaudio[ext=m4a]/bestaudio\" -g --no-playlist \"https://www.youtube.com/watch?v=" + videoId + "\"";
    STARTUPINFOA si{};
    si.cb         = sizeof(si);
    si.dwFlags    = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr;
    si.hStdError  = wr;
    PROCESS_INFORMATION pi{};
    BOOL                ok = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        return "could not start yt-dlp";
    }
    std::string out;
    char        buf[4096];
    DWORD       n = 0;
    while (ReadFile(rd, buf, sizeof(buf), &n, nullptr) && n > 0) out.append(buf, n);
    WaitForSingleObject(pi.hProcess, 30000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(rd);

    auto nl = out.find('\n');
    std::string line = out.substr(0, nl);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.rfind("http", 0) != 0) return "yt-dlp failed: " + out.substr(0, 200);
    stream.url       = line;
    stream.extension = "m4a";
    stream.contentLength = 0; // unknown: single GET
    stream.headers.clear();
    return {};
}

} // namespace

std::string parseVideoId(std::string const& textIn) {
    std::string text = textIn;
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.pop_back();
    size_t start = 0;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start]))) ++start;
    text = text.substr(start);

    if (isVideoId(text)) return text;
    auto lower = text;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    if (lower.find("youtu") == std::string::npos) return {};

    for (char const* marker : {"v=", "youtu.be/", "/shorts/", "/embed/", "/live/", "/v/"}) {
        auto pos = text.find(marker);
        if (pos != std::string::npos) {
            auto id = takeId(text, pos + std::strlen(marker));
            if (!id.empty()) return id;
        }
    }
    return {};
}

std::string search(std::string const& query, int maxResults, std::vector<TrackInfo>& out) {
    out.clear();
    json body = {
        {"context", {{"client", {{"clientName", "WEB"}, {"clientVersion", "2.20250925.01.00"}, {"hl", "en"}, {"gl", "US"}}}}},
        {"query", query},
        {"params", "EgIQAQ%3D%3D"}, // filter: videos only
    };
    std::string headers = "Content-Type: application/json\r\nUser-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
                          "Chrome/131.0.0.0 Safari/537.36\r\nX-YouTube-Client-Name: 1\r\nX-YouTube-Client-Version: 2.20250925.01.00\r\n"
                          "Origin: https://www.youtube.com\r\n";
    auto r = net::httpPost("https://www.youtube.com/youtubei/v1/search?prettyPrint=false", headers, body.dump());
    if (!r.error.empty()) return r.error;
    if (!r.ok()) return "YouTube search returned HTTP " + std::to_string(r.status);
    json j = json::parse(r.body, nullptr, false);
    if (j.is_discarded()) return "YouTube sent an unreadable search response";

    std::vector<json const*> vids;
    collectVideoRenderers(j, vids);
    for (auto const* v : vids) {
        if (!v->contains("videoId") || !(*v)["videoId"].is_string()) continue;
        TrackInfo t;
        t.videoId = (*v)["videoId"].get<std::string>();
        if (v->contains("title")) t.title = runsText((*v)["title"]);
        if (v->contains("ownerText")) t.author = runsText((*v)["ownerText"]);
        else if (v->contains("longBylineText")) t.author = runsText((*v)["longBylineText"]);
        if (v->contains("lengthText")) t.durationMs = parseClock(runsText((*v)["lengthText"]));
        if (t.title.empty()) continue;
        out.push_back(std::move(t));
        if ((int)out.size() >= maxResults) break;
    }
    return out.empty() ? "no results" : std::string();
}

int nativeClientCount() { return ProfileCount; }

char const* nativeClientName(int index) { return index >= 0 && index < ProfileCount ? Profiles[index].name : "?"; }

std::string resolveWithClient(int index, std::string const& videoId, TrackInfo& info, StreamInfo& stream) {
    if (index < 0 || index >= ProfileCount) return "unknown client";
    std::string key = videoId + "#" + std::to_string(index);
    {
        std::lock_guard<std::mutex> l(gCacheMutex);
        auto it = gCache.find(key);
        if (it != gCache.end() && std::chrono::steady_clock::now() - it->second.at < std::chrono::minutes(20)) {
            if (info.title.empty()) info = it->second.info;
            else info.durationMs = it->second.info.durationMs ? it->second.info.durationMs : info.durationMs;
            stream = it->second.stream;
            return {};
        }
    }
    TrackInfo  i = info;
    StreamInfo s;
    std::string err = requestPlayer(Profiles[index], videoId, i, s);
    if (!err.empty()) return err;
    info   = i;
    stream = s;
    std::lock_guard<std::mutex> l(gCacheMutex);
    gCache[key] = {info, stream, std::chrono::steady_clock::now()};
    return {};
}

std::string resolveWithYtdlp(std::string const& exe, std::string const& videoId, StreamInfo& stream) {
    return ytdlpResolve(exe, videoId, stream);
}

void forgetStreams(std::string const& videoId) {
    std::lock_guard<std::mutex> l(gCacheMutex);
    for (auto it = gCache.begin(); it != gCache.end();) {
        if (it->first.rfind(videoId + "#", 0) == 0) it = gCache.erase(it);
        else ++it;
    }
}

// Metadata (title, duration) plus the first stream any client offers. Whether that stream can actually be
// downloaded is only known once the download starts; the player retries with the other clients then.
std::string resolve(std::string const& videoId, std::string const& ytdlpFallback, TrackInfo& info, StreamInfo& stream) {
    std::string errors;
    for (int i = 0; i < ProfileCount; ++i) {
        std::string err = resolveWithClient(i, videoId, info, stream);
        if (err.empty()) return {};
        if (!errors.empty()) errors += "; ";
        errors += err;
    }
    if (!ytdlpFallback.empty()) {
        StreamInfo s;
        std::string err = ytdlpResolve(ytdlpFallback, videoId, s);
        if (err.empty()) {
            stream = s;
            return {};
        }
        errors += "; " + err;
    }
    return errors;
}

} // namespace levi_music::yt
