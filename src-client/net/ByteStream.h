#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace levi_voicechat::net {

// Big-endian, Minecraft FriendlyByteBuf compatible (VarInt-prefixed arrays/strings).
class ByteWriter {
public:
    void u8(uint8_t v) { mData.push_back(v); }
    void boolean(bool v) { u8(v ? 1 : 0); }
    void i32(int32_t v) { be(static_cast<uint64_t>(static_cast<uint32_t>(v)), 4); }
    void i64(int64_t v) { be(static_cast<uint64_t>(v), 8); }
    void bytes(void const* p, size_t n) {
        auto const* b = static_cast<uint8_t const*>(p);
        mData.insert(mData.end(), b, b + n);
    }
    void varInt(uint32_t v) {
        while (v >= 0x80) {
            u8(static_cast<uint8_t>(v & 0x7F) | 0x80);
            v >>= 7;
        }
        u8(static_cast<uint8_t>(v));
    }
    void byteArray(void const* p, size_t n) {
        varInt(static_cast<uint32_t>(n));
        bytes(p, n);
    }
    std::vector<uint8_t> const& data() const { return mData; }
    std::vector<uint8_t>&       data() { return mData; }

private:
    void be(uint64_t v, int n) {
        for (int i = n - 1; i >= 0; --i) u8(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
    }
    std::vector<uint8_t> mData;
};

// All reads are bounds-checked; after any failure ok() is false and reads return zeros.
class ByteReader {
public:
    ByteReader(uint8_t const* p, size_t n) : mP(p), mN(n) {}

    bool   ok() const { return mOk; }
    size_t remaining() const { return mN - mPos; }

    uint8_t u8() {
        uint8_t v = 0;
        read(&v, 1);
        return v;
    }
    bool    boolean() { return u8() != 0; }
    int32_t i32() { return static_cast<int32_t>(static_cast<uint32_t>(be(4))); }
    int64_t i64() { return static_cast<int64_t>(be(8)); }
    float   f32() {
        uint32_t u = static_cast<uint32_t>(be(4));
        float    f;
        std::memcpy(&f, &u, 4);
        return f;
    }
    double f64() {
        uint64_t u = be(8);
        double   d;
        std::memcpy(&d, &u, 8);
        return d;
    }
    uint32_t varInt() {
        uint32_t v = 0;
        for (int i = 0; i < 5; ++i) {
            uint8_t b = u8();
            v |= static_cast<uint32_t>(b & 0x7F) << (7 * i);
            if (!(b & 0x80) || !mOk) return v;
        }
        mOk = false;
        return 0;
    }
    bool read(void* out, size_t n) {
        if (!mOk || n > remaining()) {
            mOk = false;
            std::memset(out, 0, n);
            return false;
        }
        std::memcpy(out, mP + mPos, n);
        mPos += n;
        return true;
    }
    std::vector<uint8_t> byteArray(size_t maxLen) {
        uint32_t n = varInt();
        if (!mOk || n > maxLen || n > remaining()) {
            mOk = false;
            return {};
        }
        std::vector<uint8_t> v(n);
        if (n) read(v.data(), n);
        return v;
    }
    std::string utf(size_t maxLen) {
        auto v = byteArray(maxLen * 4);
        return std::string(v.begin(), v.end());
    }

private:
    uint64_t be(int n) {
        uint64_t v = 0;
        for (int i = 0; i < n; ++i) v = (v << 8) | u8();
        return v;
    }
    uint8_t const* mP;
    size_t         mN;
    size_t         mPos = 0;
    bool           mOk  = true;
};

} // namespace levi_voicechat::net
