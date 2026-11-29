#include "net/ConnectionInfo.h"

#include <vector>

#include "net/ByteStream.h"

namespace levi_voicechat::net {

static bool base64Decode(std::string const& in, std::vector<uint8_t>& out) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+' || c == '-') return 62; // also accept URL-safe
        if (c == '/' || c == '_') return 63;
        return -1;
    };
    uint32_t acc  = 0;
    int      bits = 0;
    for (char c : in) {
        if (c == '=' || c == '\r' || c == '\n' || c == ' ') continue;
        int v = val(c);
        if (v < 0) return false;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFF));
        }
    }
    return true;
}

std::string ConnectionInfo::fromSecretPacketBytes(uint8_t const* data, size_t n, ConnectionInfo& out) {
    ByteReader r(data, n);
    r.read(out.secret.data(), 16);
    r.read(out.connectionId.b.data(), 16);
    out.serverPort = r.i32();
    r.read(out.playerUuid.b.data(), 16);
    out.codec             = r.u8();
    out.mtuSize           = r.i32();
    out.voiceChatDistance = r.f64();
    out.keepAliveMs       = r.i32();
    out.groupsEnabled     = r.boolean();
    out.voiceHost         = r.utf(32767);
    out.allowRecording    = r.boolean();
    if (!r.ok()) return "connection data is truncated or corrupt";
    if (out.serverPort <= 0 || out.serverPort > 65535) return "invalid voice chat port";
    if (out.codec < 0 || out.codec > 2) out.codec = 0;
    if (out.mtuSize < 512) out.mtuSize = 512;
    if (out.mtuSize > 2048) out.mtuSize = 2048;
    return {};
}

std::string ConnectionInfo::fromConnectionString(std::string const& s, ConnectionInfo& out) {
    std::string body = s;
    // trim whitespace
    while (!body.empty() && (body.back() == ' ' || body.back() == '\n' || body.back() == '\r')) body.pop_back();
    size_t start = body.find_first_not_of(" \t");
    if (start == std::string::npos) return "empty connection string";
    body = body.substr(start);
    if (body.rfind("svc:", 0) == 0) body = body.substr(4);
    std::vector<uint8_t> raw;
    if (!base64Decode(body, raw)) return "connection string is not valid base64";
    return fromSecretPacketBytes(raw.data(), raw.size(), out);
}

} // namespace levi_voicechat::net
