#pragma once

#include <cstdint>
#include <mutex>
#include <vector>

#include <windows.h>
#include <bcrypt.h>

namespace levi_voicechat::net {

// AES-128-GCM exactly like Simple Voice Chat: payload = IV(12) | ciphertext | tag(16).
class AesGcm {
public:
    AesGcm() = default;
    ~AesGcm();
    AesGcm(AesGcm const&)            = delete;
    AesGcm& operator=(AesGcm const&) = delete;

    bool init(uint8_t const key[16]);
    bool encrypt(uint8_t const* plain, size_t n, std::vector<uint8_t>& out);
    bool decrypt(uint8_t const* payload, size_t n, std::vector<uint8_t>& out);

private:
    BCRYPT_ALG_HANDLE mAlg = nullptr;
    BCRYPT_KEY_HANDLE mKey = nullptr;
    std::mutex        mMutex;
};

} // namespace levi_voicechat::net
