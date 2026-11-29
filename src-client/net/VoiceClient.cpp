// winsock2.h must come before anything that includes windows.h (net/Crypto.h does), otherwise the
// old winsock.h definitions clash with it.
#include <winsock2.h>
#include <ws2tcpip.h>

#include "net/VoiceClient.h"

#include <algorithm>

#include "net/ByteStream.h"

namespace levi_voicechat::net {

static constexpr uint8_t MagicByte = 0xFF;
enum : uint8_t {
    PktMic = 0x1, PktPlayerSound = 0x2, PktGroupSound = 0x3, PktLocationSound = 0x4, PktAuth = 0x5,
    PktAuthAck = 0x6, PktPing = 0x7, PktKeepAlive = 0x8, PktConnCheck = 0x9, PktConnCheckAck = 0xA,
};
static constexpr size_t MaxOpusPayload = 1275;

char const* toString(VoiceState s) {
    switch (s) {
    case VoiceState::Disconnected: return "disconnected";
    case VoiceState::Authenticating: return "authenticating";
    case VoiceState::Validating: return "validating";
    case VoiceState::Connected: return "connected";
    case VoiceState::Failed: return "failed";
    }
    return "?";
}

static int64_t nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

static SOCKET sockOf(std::atomic<uintptr_t> const& a) { return static_cast<SOCKET>(a.load()); }

void VoiceClient::setState(VoiceState s) {
    if (mState.exchange(s) != s && mOnState) mOnState(s);
}

std::string VoiceClient::connect(ConnectionInfo const& info, std::string const& fallbackHost) {
    disconnect();
    mInfo = info;
    if (!mCrypto.init(mInfo.secret.data())) return "failed to initialise encryption";

    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return "WSAStartup failed";

    std::string host = mInfo.voiceHost.empty() ? fallbackHost : mInfo.voiceHost;
    // SVC special values / "host:port" style are not handled; plain host names and IPs only.
    if (host.empty()) {
        return "no voice chat host known (set voiceHost in config or put it in the connection data)";
    }

    addrinfo hints{};
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    addrinfo* res     = nullptr;
    std::string port  = std::to_string(mInfo.serverPort);
    if (getaddrinfo(host.c_str(), port.c_str(), &hints, &res) != 0 || !res) {
        return "could not resolve voice chat host '" + host + "'";
    }

    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        freeaddrinfo(res);
        return "could not create UDP socket";
    }
    if (::connect(s, res->ai_addr, (int)res->ai_addrlen) != 0) {
        closesocket(s);
        freeaddrinfo(res);
        return "could not connect UDP socket";
    }
    freeaddrinfo(res);

    DWORD timeout = 200;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<char const*>(&timeout), sizeof(timeout));

    mSocket = static_cast<uintptr_t>(s);
    mRun    = true;
    mMicSeq = 0;
    {
        std::lock_guard<std::mutex> l(mNonceMutex);
        mNonce.clear();
    }
    mLastKeepAliveMs = nowMs();
    setState(VoiceState::Authenticating);
    mRecv = std::thread([this] { recvLoop(); });
    mAuth = std::thread([this] { authLoop(); });
    return {};
}

void VoiceClient::disconnect() {
    mRun = false;
    if (mAuth.joinable()) mAuth.join();
    if (mRecv.joinable()) mRecv.join();
    SOCKET s = sockOf(mSocket);
    if (s != INVALID_SOCKET) {
        closesocket(s);
        mSocket = ~uintptr_t(0);
    }
    setState(VoiceState::Disconnected);
}

bool VoiceClient::sendMessage(uint8_t type, std::vector<uint8_t> const& body) {
    SOCKET s = sockOf(mSocket);
    if (s == INVALID_SOCKET) return false;

    std::vector<uint8_t> plain;
    plain.reserve(1 + body.size());
    plain.push_back(type);
    plain.insert(plain.end(), body.begin(), body.end());

    std::vector<uint8_t> enc;
    if (!mCrypto.encrypt(plain.data(), plain.size(), enc)) return false;

    ByteWriter w;
    w.u8(MagicByte);
    w.bytes(mInfo.connectionId.b.data(), 16);
    w.byteArray(enc.data(), enc.size());

    std::lock_guard<std::mutex> l(mSendMutex);
    int sent = ::send(s, reinterpret_cast<char const*>(w.data().data()), (int)w.data().size(), 0);
    return sent == (int)w.data().size();
}

bool VoiceClient::sendMic(uint8_t const* opus, size_t n, bool whispering) {
    if (mState.load() != VoiceState::Connected || n > MaxOpusPayload) return false;
    ByteWriter w;
    w.byteArray(opus, n);
    w.i64(mMicSeq.fetch_add(1));
    w.boolean(whispering);
    return sendMessage(PktMic, w.data());
}

void VoiceClient::authLoop() {
    while (mRun.load()) {
        VoiceState st = mState.load();
        if (st == VoiceState::Connected) break;
        if (st == VoiceState::Authenticating) {
            sendMessage(PktAuth, {});
        } else if (st == VoiceState::Validating) {
            std::vector<uint8_t> nonce;
            {
                std::lock_guard<std::mutex> l(mNonceMutex);
                nonce = mNonce;
            }
            sendMessage(PktConnCheck, nonce);
        }
        for (int i = 0; i < 10 && mRun.load(); ++i) Sleep(100);
    }
}

void VoiceClient::recvLoop() {
    std::vector<uint8_t> buf(4096);
    std::vector<uint8_t> plain;
    while (mRun.load()) {
        SOCKET s = sockOf(mSocket);
        int    n = ::recv(s, reinterpret_cast<char*>(buf.data()), (int)buf.size(), 0);
        if (n == SOCKET_ERROR) {
            int e = WSAGetLastError();
            if (e == WSAETIMEDOUT || e == WSAECONNRESET /* ICMP unreachable on connected UDP */) {
                if (mState.load() == VoiceState::Connected
                    && nowMs() - mLastKeepAliveMs.load() > std::max(mInfo.keepAliveMs, 1000) * 10LL) {
                    setState(VoiceState::Disconnected);
                    mRun = false;
                }
                continue;
            }
            if (!mRun.load()) break;
            continue;
        }
        if (n < 2) continue;

        ByteReader r(buf.data(), (size_t)n);
        if (r.u8() != MagicByte) continue;
        auto enc = r.byteArray(2048);
        if (!r.ok() || !mCrypto.decrypt(enc.data(), enc.size(), plain) || plain.empty()) continue;

        ByteReader p(plain.data(), plain.size());
        uint8_t    type = p.u8();
        switch (type) {
        case PktAuthAck: {
            if (mState.load() != VoiceState::Authenticating) break;
            std::vector<uint8_t> nonce(16);
            p.read(nonce.data(), 16);
            if (!p.ok()) break;
            {
                std::lock_guard<std::mutex> l(mNonceMutex);
                mNonce = nonce;
            }
            setState(VoiceState::Validating);
            break;
        }
        case PktConnCheckAck:
            if (mState.load() == VoiceState::Validating) {
                mLastKeepAliveMs = nowMs();
                setState(VoiceState::Connected);
            }
            break;
        case PktKeepAlive:
            mLastKeepAliveMs = nowMs();
            sendMessage(PktKeepAlive, {});
            break;
        case PktPing: {
            std::vector<uint8_t> body(plain.begin() + 1, plain.end());
            sendMessage(PktPing, body);
            break;
        }
        case PktPlayerSound:
        case PktGroupSound:
        case PktLocationSound: {
            SoundEvent ev;
            ev.group = type == PktGroupSound;
            Uuid channel;
            p.read(channel.b.data(), 16);
            p.read(ev.sender.b.data(), 16);
            if (type == PktLocationSound) {
                p.f64();
                p.f64();
                p.f64();
            }
            ev.opus     = p.byteArray(MaxOpusPayload);
            ev.sequence = p.i64();
            if (type != PktGroupSound) ev.distance = p.f32();
            uint8_t flags = p.u8();
            if (!p.ok()) break;
            ev.whispering = type == PktPlayerSound && (flags & 0x1);
            if (mOnSound) mOnSound(std::move(ev));
            break;
        }
        default: break;
        }
    }
}

} // namespace levi_voicechat::net
