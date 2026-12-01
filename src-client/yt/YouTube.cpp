#include "yt/YouTube.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <chrono>
#include <map>
#include <mutex>

#include <nlohmann/json.hpp>

#include <windows.h>

#include <thread>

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
};

// Mobile/TV clients return directly downloadable URLs (no signature/n-parameter deciphering
// needed). Profile set follows what still works without PO tokens (as of Dec 2026, tracked
// against yt-dlp's defaults): ANDROID_VR started requiring GVS PO tokens in Aug 2026 and was
// dropped; tv_samsung and visionos are yt-dlp's current defaults. Every candidate is verified
// below before it is accepted, so a broken profile can never poison the cache.
ClientProfile const Profiles[] = {
    {"TVHTML5", "7", "5.20260707",
     "Mozilla/5.0 (SMART-TV; Linux; Tizen 2.4.0) AppleWebKit/538.1 (KHTML, like Gecko) Version/2.4.0 TV Safari/538.1",
     R"({"clientName":"TVHTML5","clientVersion":"5.20260707","deviceMake":"Samsung","deviceModel":"UKS9800","osName":"Tizen","osVersion":"2.4.0"})"},
    {"VISIONOS", "101", "1.02",
     "Mozilla/5.0 (Macintosh; Intel Mac OS X 15_7_3) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.0 Safari/605.1.15",
     R"({"clientName":"VISIONOS","clientVersion":"1.02","deviceMake":"Apple","deviceModel":"RealityDevice17,1","osName":"visionOS","osVersion":"26.5.23O471"})"},
    {"IOS", "5", "20.10.4", "com.google.ios.youtube/20.10.4 (iPhone16,2; U; CPU iOS 18_3_2 like Mac OS X;)",
     R"({"clientName":"IOS","clientVersion":"20.10.4","deviceMake":"Apple","deviceModel":"iPhone16,2","osName":"iPhone","osVersion":"18.3.2.22D82"})"},
};

struct Cached {
    TrackInfo  info;
    StreamInfo stream;
    std::chrono::steady_clock::time_point at;
};
std::mutex               gCacheMutex;
std::map<std::string, Cached> gCache;
std::atomic<bool>        gPrefetchBusy{false};

std::string requestPlayer(ClientProfile const& p, std::string const& videoId, TrackInfo& info, StreamInfo& stream) {
    json ctx = json::parse(p.contextJson);
    ctx["hl"] = "en";
    ctx["gl"] = "US";
    json body = {
        {"context", {{"client", ctx}}},
        {"videoId", videoId},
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
    stream.headers  = std::string("User-Agent: ") + p.userAgent + "\r\n";
    stream.extension = bestRank == 1 ? "mp4" : "m4a";
    try {
        stream.contentLength = std::stoll(best->value("contentLength", "0"));
    } catch (...) {
        stream.contentLength = 0;
    }

    // Verify the URL actually serves data before accepting it. Broken client profiles resolve
    // fine but 404 (or 403) on download; without this check the dead URL would be cached for
    // 20 minutes and playback would fail even though another profile would have worked.
    {
        char const* sep  = stream.url.find('?') == std::string::npos ? "?" : "&";
        auto probe = net::httpGet(stream.url + sep + "range=0-99", stream.headers);
        if (!probe.error.empty()) return std::string(p.name) + ": probe request failed (" + probe.error + ")";
        if (probe.status < 200 || probe.status >= 300 || probe.body.empty()) {
            return std::string(p.name) + ": stream URL not downloadable (HTTP "
                 + std::to_string(probe.status) + ")";
        }
    }
    return {};
}

// ---- yt-dlp (primary resolver) ----------------------------------------------------------------
// Current yt-dlp releases need an external JS runtime (Deno) to solve YouTube's challenges; it
// is found automatically when it sits next to yt-dlp.exe, so the CI package bundles both.
std::string findYtdlp(std::string const& configured, std::string const& modDir) {
    auto exists = [](std::string const& p) {
        if (p.empty()) return false;
        DWORD a = GetFileAttributesA(p.c_str());
        return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
    };
    if (exists(configured)) return configured;
    if (!modDir.empty()) {
        std::string p = modDir;
        if (p.back() != '\\' && p.back() != '/') p += '\\';
        p += "yt-dlp.exe";
        if (exists(p)) return p;
    }
    char buf[MAX_PATH]{};
    if (SearchPathA(nullptr, "yt-dlp.exe", nullptr, MAX_PATH, buf, nullptr) > 0) return buf;
    return {};
}

struct YtdlpResult {
    std::string out; // stdout (JSON)
    std::string err; // stderr (diagnostics)
};

// Runs yt-dlp capturing stdout and stderr separately (mixing them would corrupt JSON). The
// watchdog kills a hung run so the worker thread can never wedge.
YtdlpResult runYtdlp(std::string const& exe, std::string const& args, int timeoutMs) {
    YtdlpResult res;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE outR = nullptr, outW = nullptr, errR = nullptr, errW = nullptr;
    if (!CreatePipe(&outR, &outW, &sa, 0) || !CreatePipe(&errR, &errW, &sa, 0)) {
        if (outR) CloseHandle(outR);
        if (outW) CloseHandle(outW);
        if (errR) CloseHandle(errR);
        if (errW) CloseHandle(errW);
        res.err = "pipe failed";
        return res;
    }
    SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(errR, HANDLE_FLAG_INHERIT, 0);

    std::string cmd = "\"" + exe + "\" " + args;
    STARTUPINFOA si{};
    si.cb          = sizeof(si);
    si.dwFlags     = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput  = outW;
    si.hStdError   = errW;
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(outW);
    CloseHandle(errW);
    if (!ok) {
        CloseHandle(outR);
        CloseHandle(errR);
        res.err = "could not start yt-dlp";
        return res;
    }

    std::thread watchdog([&] {
        if (WaitForSingleObject(pi.hProcess, (DWORD)timeoutMs) == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, (UINT)-1);
    });

    auto drain = [&](HANDLE h, std::string& dst) {
        char  buf[8192];
        DWORD n = 0;
        while (ReadFile(h, buf, sizeof(buf), &n, nullptr) && n > 0) dst.append(buf, n);
    };
    drain(outR, res.out);
    drain(errR, res.err);

    WaitForSingleObject(pi.hProcess, 5000);
    watchdog.join();
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(outR);
    CloseHandle(errR);
    return res;
}

std::string ytdlpResolve(std::string const& exe, std::string const& videoId, TrackInfo& info, StreamInfo& stream) {
    YtdlpResult r = runYtdlp(
        exe,
        "--dump-single-json -f \"bestaudio[ext=m4a]/bestaudio\" --no-playlist --no-warnings \"https://www.youtube.com/watch?v=" + videoId + "\"",
        60000
    );
    json j = json::parse(r.out, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        std::string msg = r.err.empty() ? "no output" : r.err;
        if (msg.size() > 220) msg = msg.substr(msg.size() - 220); // the tail usually holds the actual error line
        return "yt-dlp failed: " + msg;
    }
    auto jStr = [](json const& o, char const* k) -> std::string {
        return o.contains(k) && o[k].is_string() ? o[k].get<std::string>() : std::string();
    };
    auto jNum = [](json const& o, char const* k) -> double {
        return o.contains(k) && o[k].is_number() ? o[k].get<double>() : 0.0;
    };
    if (jStr(j, "url").empty()) return "yt-dlp: no downloadable stream in output";
    stream.url       = jStr(j, "url");
    std::string ext  = jStr(j, "ext");
    stream.extension = ext == "mp4" ? "mp4" : "m4a";
    stream.mimeType  = ext == "mp4" ? "video/mp4" : "audio/mp4";
    if (j.contains("http_headers") && j["http_headers"].is_object() && jStr(j["http_headers"], "User-Agent").size() > 0)
        stream.headers = "User-Agent: " + jStr(j["http_headers"], "User-Agent") + "\r\n";
    stream.contentLength = (int64_t)jNum(j, "filesize");
    if (!stream.contentLength) stream.contentLength = (int64_t)jNum(j, "filesize_approx");
    if (info.title.empty()) info.title = jStr(j, "title");
    if (info.author.empty()) info.author = jStr(j, "channel").empty() ? jStr(j, "uploader") : jStr(j, "channel");
    if (!info.durationMs) info.durationMs = (int64_t)(jNum(j, "duration") * 1000.0);
    info.videoId = videoId;
    return {};
}

std::string ytdlpSearch(std::string const& exe, std::string const& query, int maxResults, std::vector<TrackInfo>& out) {
    YtdlpResult r = runYtdlp(
        exe,
        "--flat-playlist --dump-single-json --no-warnings \"ytsearch" + std::to_string(maxResults) + ":" + query + "\"",
        45000
    );
    json j = json::parse(r.out, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        std::string msg = r.err.empty() ? "no output" : r.err;
        if (msg.size() > 160) msg = msg.substr(msg.size() - 160);
        return "yt-dlp search failed: " + msg;
    }
    if (!j.contains("entries") || !j["entries"].is_array()) return "yt-dlp search: no entries";
    for (auto const& e : j["entries"]) {
        if (!e.is_object()) continue;
        TrackInfo t;
        t.videoId = e.contains("id") && e["id"].is_string() ? e["id"].get<std::string>() : std::string();
        t.title   = e.contains("title") && e["title"].is_string() ? e["title"].get<std::string>() : std::string();
        if (e.contains("uploader") && e["uploader"].is_string()) t.author = e["uploader"].get<std::string>();
        else if (e.contains("channel") && e["channel"].is_string()) t.author = e["channel"].get<std::string>();
        t.durationMs = (int64_t)((e.contains("duration") && e["duration"].is_number() ? e["duration"].get<double>() : 0.0) * 1000.0);
        if (t.videoId.empty() || t.title.empty()) continue;
        out.push_back(std::move(t));
        if ((int)out.size() >= maxResults) break;
    }
    return out.empty() ? "yt-dlp search: no results" : std::string();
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

std::string innertubeSearch(std::string const& query, int maxResults, std::vector<TrackInfo>& out) {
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

std::string search(
    std::string const& query, int maxResults, std::string const& ytdlpCfg, std::string const& modDir, std::vector<TrackInfo>& out
) {
    // The InnerTube WEB search client is fast and still works; yt-dlp (flat playlist) takes over
    // when it breaks. Both block; callers run this on a worker thread.
    std::string err = innertubeSearch(query, maxResults, out);
    if (err.empty() && !out.empty()) return {};

    std::string exe = findYtdlp(ytdlpCfg, modDir);
    if (exe.empty()) return err;

    std::vector<TrackInfo> viaYtdlp;
    std::string            err2 = ytdlpSearch(exe, query, maxResults, viaYtdlp);
    if (!viaYtdlp.empty()) {
        out = std::move(viaYtdlp);
        return {};
    }
    if (err.empty()) err = err2;
    else if (!err2.empty()) err += "; " + err2;
    return err;
}

std::string resolve(
    std::string const& videoId, std::string const& ytdlpCfg, std::string const& modDir, TrackInfo& info, StreamInfo& stream
) {
    {
        std::lock_guard<std::mutex> l(gCacheMutex);
        auto it = gCache.find(videoId);
        if (it != gCache.end() && std::chrono::steady_clock::now() - it->second.at < std::chrono::minutes(20)) {
            if (info.title.empty()) info = it->second.info;
            else info.durationMs = it->second.info.durationMs ? it->second.info.durationMs : info.durationMs;
            stream = it->second.stream;
            return {};
        }
    }

    // yt-dlp first: its client handling tracks YouTube's churn, while the InnerTube profiles
    // below keep breaking and are only a fallback for machines without yt-dlp.
    std::string errors;
    std::string exe = findYtdlp(ytdlpCfg, modDir);
    if (!exe.empty()) {
        TrackInfo  i = info;
        StreamInfo s;
        std::string err = ytdlpResolve(exe, videoId, i, s);
        if (err.empty()) {
            info   = i;
            stream = s;
            std::lock_guard<std::mutex> l(gCacheMutex);
            gCache[videoId] = {info, stream, std::chrono::steady_clock::now()};
            return {};
        }
        errors = "yt-dlp: " + err;
    }

    for (auto const& p : Profiles) {
        TrackInfo  i = info;
        StreamInfo s;
        std::string err = requestPlayer(p, videoId, i, s);
        if (err.empty()) {
            info   = i;
            stream = s;
            std::lock_guard<std::mutex> l(gCacheMutex);
            gCache[videoId] = {info, stream, std::chrono::steady_clock::now()};
            return {};
        }
        if (!errors.empty()) errors += "; ";
        errors += err;
    }
    if (exe.empty()) errors += "; yt-dlp.exe not found (checked the configured path, the mod directory and PATH)";
    return errors;
}

void prefetch(std::vector<TrackInfo> tracks, std::string const& ytdlpCfg, std::string const& modDir) {
    if (tracks.empty()) return;
    if (gPrefetchBusy.exchange(true)) return; // at most one prefetch at a time
    std::thread([tracks = std::move(tracks), ytdlpCfg, modDir] {
        try {
            // Skip tracks whose stream is already cached and fresh (resolve() re-caches the rest).
            std::vector<TrackInfo> todo;
            {
                std::lock_guard<std::mutex> l(gCacheMutex);
                auto const now = std::chrono::steady_clock::now();
                for (auto const& t : tracks) {
                    auto it = gCache.find(t.videoId);
                    if (it == gCache.end() || now - it->second.at >= std::chrono::minutes(20)) todo.push_back(t);
                }
            }
            for (auto const& t : todo) {
                TrackInfo  i = t;
                StreamInfo s;
                // Stop at the first failure: it usually means the resolver itself is down, and
                // grinding through the rest would only burn CPU on the user's machine.
                if (!resolve(t.videoId, ytdlpCfg, modDir, i, s).empty()) break;
            }
        } catch (...) {
        }
        gPrefetchBusy.store(false);
    }).detach();
}

} // namespace levi_music::yt
