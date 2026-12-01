#include "net/Http.h"

#include <algorithm>
#include <fstream>

#include <windows.h>
#include <winhttp.h>

namespace levi_music::net {

namespace {

std::wstring widen(std::string const& s) {
    if (s.empty()) return {};
    int          n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n > 0 ? (size_t)n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

struct Handle {
    HINTERNET h = nullptr;
    Handle() = default;
    explicit Handle(HINTERNET x) : h(x) {}
    ~Handle() {
        if (h) WinHttpCloseHandle(h);
    }
    Handle(Handle const&)            = delete;
    Handle& operator=(Handle const&) = delete;
    explicit operator bool() const { return h != nullptr; }
};

std::string lastError(char const* what) {
    return std::string(what) + " (WinHTTP error " + std::to_string(GetLastError()) + ")";
}

// Core request. If `sink` is set the body is streamed to it instead of being collected in the result.
HttpResult request(
    wchar_t const* method, std::string const& url, std::string const& headers, std::string const* body,
    std::atomic<bool> const* cancel, std::function<bool(char const*, size_t)> const* sink
) {
    HttpResult res;
    std::wstring wurl = widen(url);

    URL_COMPONENTS uc{};
    uc.dwStructSize     = sizeof(uc);
    uc.dwSchemeLength   = (DWORD)-1;
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength  = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(wurl.c_str(), (DWORD)wurl.size(), 0, &uc)) {
        res.error = "invalid URL";
        return res;
    }
    std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    path += std::wstring(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    bool secure = uc.nScheme == INTERNET_SCHEME_HTTPS;

    Handle session(WinHttpOpen(L"LeviMusic/0.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) {
        res.error = lastError("WinHttpOpen failed");
        return res;
    }
    WinHttpSetTimeouts(session.h, 10000, 10000, 20000, 30000);
    DWORD decomp = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(session.h, WINHTTP_OPTION_DECOMPRESSION, &decomp, sizeof(decomp));

    Handle conn(WinHttpConnect(session.h, host.c_str(), uc.nPort, 0));
    if (!conn) {
        res.error = lastError("connect failed");
        return res;
    }
    Handle req(WinHttpOpenRequest(
        conn.h, method, path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0
    ));
    if (!req) {
        res.error = lastError("open request failed");
        return res;
    }

    std::wstring wh = widen(headers);
    LPCWSTR      hp = wh.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : wh.c_str();
    DWORD        hl = wh.empty() ? 0 : (DWORD)-1;
    LPVOID       bp = body && !body->empty() ? (LPVOID)body->data() : WINHTTP_NO_REQUEST_DATA;
    DWORD        bl = body ? (DWORD)body->size() : 0;
    if (!WinHttpSendRequest(req.h, hp, hl, bp, bl, bl, 0)) {
        res.error = lastError("send failed");
        return res;
    }
    if (!WinHttpReceiveResponse(req.h, nullptr)) {
        res.error = lastError("no response");
        return res;
    }
    DWORD status = 0, sz = sizeof(status);
    WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
    res.status = (int)status;

    std::string buf(64 * 1024, '\0');
    for (;;) {
        if (cancel && cancel->load()) {
            res.error = "cancelled";
            return res;
        }
        DWORD got = 0;
        if (!WinHttpReadData(req.h, buf.data(), (DWORD)buf.size(), &got)) {
            res.error = lastError("read failed");
            return res;
        }
        if (got == 0) break;
        if (sink) {
            if (!(*sink)(buf.data(), got)) {
                res.error = "write failed";
                return res;
            }
        } else {
            res.body.append(buf.data(), got);
            if (res.body.size() > 64u * 1024 * 1024) {
                res.error = "response too large";
                return res;
            }
        }
    }
    return res;
}

} // namespace

HttpResult httpGet(std::string const& url, std::string const& headers, std::atomic<bool> const* cancel) {
    return request(L"GET", url, headers, nullptr, cancel, nullptr);
}

HttpResult httpPost(std::string const& url, std::string const& headers, std::string const& body) {
    return request(L"POST", url, headers, &body, nullptr, nullptr);
}

std::string downloadFile(
    std::string const& url, std::string const& headers, std::filesystem::path const& outFile, int64_t totalSize,
    std::atomic<bool> const& cancel, std::function<void(int64_t, int64_t)> const& progress
) {
    std::error_code ec;
    std::filesystem::create_directories(outFile.parent_path(), ec);
    std::ofstream out(outFile, std::ios::binary | std::ios::trunc);
    if (!out) return "cannot write " + outFile.string();

    int64_t done = 0;
    auto    sink = [&](char const* p, size_t n) {
        out.write(p, (std::streamsize)n);
        done += (int64_t)n;
        if (progress) progress(done, totalSize);
        return (bool)out;
    };
    std::function<bool(char const*, size_t)> sinkFn = sink;

    if (totalSize > 0) {
        constexpr int64_t Chunk = 10 * 1024 * 1024; // YouTube's mobile clients use 10 MiB ranges
        char const*       sep   = url.find('?') == std::string::npos ? "?" : "&";
        int64_t           start = 0;
        while (start < totalSize) {
            if (cancel.load()) return "cancelled";
            int64_t     end   = std::min(start + Chunk, totalSize) - 1;
            std::string chunkUrl = url + sep + "range=" + std::to_string(start) + "-" + std::to_string(end);
            int64_t     before = done;
            auto        r      = request(L"GET", chunkUrl, headers, nullptr, &cancel, &sinkFn);
            if (!r.error.empty()) return r.error;
            if (r.status < 200 || r.status >= 300) return "HTTP " + std::to_string(r.status) + " while downloading audio";
            if (done == before) return "empty download response";
            start = done; // continue from what was actually received
        }
    } else {
        auto r = request(L"GET", url, headers, nullptr, &cancel, &sinkFn);
        if (!r.error.empty()) return r.error;
        if (r.status < 200 || r.status >= 300) return "HTTP " + std::to_string(r.status) + " while downloading audio";
    }
    out.flush();
    return done > 0 ? std::string() : std::string("downloaded file is empty");
}

} // namespace levi_music::net
