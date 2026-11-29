#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>

namespace levi_voicechat::net {

struct Uuid {
    std::array<uint8_t, 16> b{}; // same byte order as Java's writeUUID (msb then lsb, big-endian)

    bool operator==(Uuid const& o) const { return b == o.b; }
    bool operator<(Uuid const& o) const { return b < o.b; }
    bool isNil() const {
        for (auto v : b)
            if (v) return false;
        return true;
    }

    std::string toString() const {
        static char const* hex = "0123456789abcdef";
        std::string        s;
        for (int i = 0; i < 16; ++i) {
            if (i == 4 || i == 6 || i == 8 || i == 10) s.push_back('-');
            s.push_back(hex[b[i] >> 4]);
            s.push_back(hex[b[i] & 15]);
        }
        return s;
    }

    static bool parse(std::string const& str, Uuid& out) {
        int  n = 0;
        int  hi = -1;
        for (char c : str) {
            if (c == '-') continue;
            int v;
            if (c >= '0' && c <= '9') v = c - '0';
            else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
            else return false;
            if (hi < 0) hi = v;
            else {
                if (n >= 16) return false;
                out.b[n++] = static_cast<uint8_t>(hi << 4 | v);
                hi = -1;
            }
        }
        return n == 16 && hi < 0;
    }
};

struct UuidHash {
    size_t operator()(Uuid const& u) const {
        size_t h = 1469598103934665603ull;
        for (auto v : u.b) h = (h ^ v) * 1099511628211ull;
        return h;
    }
};

} // namespace levi_voicechat::net
