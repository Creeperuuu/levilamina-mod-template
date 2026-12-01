#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace levi_music::net {

struct HttpResult {
    int         status = 0;
    std::string body;
    std::string error; // transport-level error (empty if a response was received)
    bool        ok() const { return error.empty() && status >= 200 && status < 300; }
};

// `headers` is a block of "Name: value\r\n" lines. Requests follow redirects and accept gzip/deflate.
HttpResult httpGet(std::string const& url, std::string const& headers = {}, std::atomic<bool> const* cancel = nullptr);
HttpResult httpPost(std::string const& url, std::string const& headers, std::string const& body);

// Downloads `url` into `outFile`. If `totalSize` is known the file is fetched in ranged chunks
// (`&range=a-b`, the way YouTube's mobile clients do it); otherwise with a single GET.
// Returns an empty string on success, else an error message.
std::string downloadFile(
    std::string const&                          url,
    std::string const&                          headers,
    std::filesystem::path const&                outFile,
    int64_t                                     totalSize,
    std::atomic<bool> const&                    cancel,
    std::function<void(int64_t, int64_t)> const& progress
);

} // namespace levi_music::net
