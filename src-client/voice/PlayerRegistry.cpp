#include "voice/PlayerRegistry.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <sstream>

namespace levi_voicechat::voice {

static int64_t nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void PlayerRegistry::setStorage(std::filesystem::path file) {
    std::lock_guard<std::mutex> l(mMutex);
    mFile = std::move(file);
}

PlayerEntry& PlayerRegistry::entry(net::Uuid const& id) {
    auto it = mPlayers.find(id);
    if (it == mPlayers.end()) {
        PlayerEntry e;
        e.id = id;
        it   = mPlayers.emplace(id, std::move(e)).first;
    }
    return it->second;
}

// File format, one player per line:  <uuid> <volume 0..2> <muted 0|1> [name...]
void PlayerRegistry::load() {
    std::lock_guard<std::mutex> l(mMutex);
    if (mFile.empty()) return;
    std::ifstream in(mFile);
    if (!in) return;
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream ss(line);
        std::string        uuidStr;
        float              vol = 1.0f;
        int                muted = 0;
        if (!(ss >> uuidStr >> vol >> muted)) continue;
        net::Uuid id;
        if (!net::Uuid::parse(uuidStr, id)) continue;
        std::string name;
        std::getline(ss, name);
        if (!name.empty() && name.front() == ' ') name.erase(0, 1);
        auto& e  = entry(id);
        e.volume = std::clamp(vol, 0.0f, 2.0f);
        e.muted  = muted != 0;
        if (!name.empty()) e.name = name;
    }
    mDirty = false;
}

void PlayerRegistry::save() {
    std::lock_guard<std::mutex> l(mMutex);
    if (mFile.empty() || !mDirty) return;
    std::error_code ec;
    std::filesystem::create_directories(mFile.parent_path(), ec);
    std::ofstream out(mFile, std::ios::trunc);
    if (!out) return;
    for (auto const& [id, e] : mPlayers) {
        // Only persist players with non-default settings.
        if (e.volume == 1.0f && !e.muted) continue;
        out << id.toString() << ' ' << e.volume << ' ' << (e.muted ? 1 : 0);
        if (!e.name.empty()) out << ' ' << e.name;
        out << '\n';
    }
    mDirty = false;
}

void PlayerRegistry::markSpeaking(net::Uuid const& id, bool group) {
    std::lock_guard<std::mutex> l(mMutex);
    auto&                       e = entry(id);
    e.lastSpokeMs                 = nowMs();
    e.inGroup                     = group;
}

void PlayerRegistry::setName(net::Uuid const& id, std::string const& name) {
    std::lock_guard<std::mutex> l(mMutex);
    auto&                       e = entry(id);
    if (e.name != name) {
        e.name = name;
        if (e.volume != 1.0f || e.muted) mDirty = true;
    }
}

void PlayerRegistry::setVolume(net::Uuid const& id, float volume) {
    std::lock_guard<std::mutex> l(mMutex);
    entry(id).volume = std::clamp(volume, 0.0f, 2.0f);
    mDirty           = true;
}

void PlayerRegistry::setMuted(net::Uuid const& id, bool muted) {
    std::lock_guard<std::mutex> l(mMutex);
    entry(id).muted = muted;
    mDirty          = true;
}

float PlayerRegistry::effectiveVolume(net::Uuid const& id) {
    std::lock_guard<std::mutex> l(mMutex);
    auto it = mPlayers.find(id);
    if (it == mPlayers.end()) return 1.0f;
    return it->second.muted ? 0.0f : it->second.volume;
}

float PlayerRegistry::volume(net::Uuid const& id) {
    std::lock_guard<std::mutex> l(mMutex);
    auto it = mPlayers.find(id);
    return it == mPlayers.end() ? 1.0f : it->second.volume;
}

bool PlayerRegistry::muted(net::Uuid const& id) {
    std::lock_guard<std::mutex> l(mMutex);
    auto it = mPlayers.find(id);
    return it != mPlayers.end() && it->second.muted;
}

std::string PlayerRegistry::displayName(PlayerEntry const& p) {
    return p.name.empty() ? p.id.toString().substr(0, 8) : p.name;
}

std::vector<PlayerEntry> PlayerRegistry::snapshot() {
    std::lock_guard<std::mutex> l(mMutex);
    int64_t                     now = nowMs();
    std::vector<PlayerEntry>    out;
    out.reserve(mPlayers.size());
    for (auto const& [id, e] : mPlayers) {
        PlayerEntry c = e;
        c.speaking    = c.lastSpokeMs != 0 && now - c.lastSpokeMs < 300;
        out.push_back(std::move(c));
    }
    std::sort(out.begin(), out.end(), [](PlayerEntry const& a, PlayerEntry const& b) {
        return displayName(a) < displayName(b);
    });
    return out;
}

bool PlayerRegistry::anySpeaking() {
    std::lock_guard<std::mutex> l(mMutex);
    int64_t                     now = nowMs();
    for (auto const& [id, e] : mPlayers)
        if (e.lastSpokeMs != 0 && now - e.lastSpokeMs < 300 && !e.muted) return true;
    return false;
}

} // namespace levi_voicechat::voice
