#include "net/Crypto.h"

#include <cstring>

namespace levi_voicechat::net {

static constexpr ULONG IvSize  = 12;
static constexpr ULONG TagSize = 16;

AesGcm::~AesGcm() {
    if (mKey) BCryptDestroyKey(mKey);
    if (mAlg) BCryptCloseAlgorithmProvider(mAlg, 0);
}

bool AesGcm::init(uint8_t const key[16]) {
    if (BCryptOpenAlgorithmProvider(&mAlg, BCRYPT_AES_ALGORITHM, nullptr, 0) < 0) return false;
    if (BCryptSetProperty(
            mAlg,
            BCRYPT_CHAINING_MODE,
            reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
            sizeof(BCRYPT_CHAIN_MODE_GCM),
            0
        ) < 0)
        return false;
    return BCryptGenerateSymmetricKey(mAlg, &mKey, nullptr, 0, const_cast<PUCHAR>(key), 16, 0) >= 0;
}

bool AesGcm::encrypt(uint8_t const* plain, size_t n, std::vector<uint8_t>& out) {
    if (!mKey) return false;
    out.assign(IvSize + n + TagSize, 0);
    uint8_t* iv  = out.data();
    uint8_t* ct  = out.data() + IvSize;
    uint8_t* tag = out.data() + IvSize + n;
    if (BCryptGenRandom(nullptr, iv, IvSize, BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return false;

    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = iv;
    info.cbNonce = IvSize;
    info.pbTag   = tag;
    info.cbTag   = TagSize;

    ULONG                       written = 0;
    std::lock_guard<std::mutex> lock(mMutex);
    NTSTATUS st = BCryptEncrypt(mKey, const_cast<PUCHAR>(plain), (ULONG)n, &info, nullptr, 0, ct, (ULONG)n, &written, 0);
    return st >= 0 && written == n;
}

bool AesGcm::decrypt(uint8_t const* payload, size_t n, std::vector<uint8_t>& out) {
    if (!mKey || n < IvSize + TagSize) return false;
    size_t         ctLen = n - IvSize - TagSize;
    uint8_t        iv[IvSize];
    uint8_t        tag[TagSize];
    std::memcpy(iv, payload, IvSize);
    std::memcpy(tag, payload + IvSize + ctLen, TagSize);

    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = iv;
    info.cbNonce = IvSize;
    info.pbTag   = tag;
    info.cbTag   = TagSize;

    out.assign(ctLen, 0);
    ULONG                       written = 0;
    std::lock_guard<std::mutex> lock(mMutex);
    NTSTATUS st = BCryptDecrypt(
        mKey, const_cast<PUCHAR>(payload + IvSize), (ULONG)ctLen, &info, nullptr, 0, out.data(), (ULONG)ctLen, &written, 0
    );
    return st >= 0 && written == ctLen;
}

} // namespace levi_voicechat::net
