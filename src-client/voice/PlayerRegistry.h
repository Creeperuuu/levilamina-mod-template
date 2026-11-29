#pragma once

#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "net/Uuid.h"

namespace levi_voicechat::voice {

struct PlayerEntry {
    net::Uuid   id;
    std::string name;            // empty until a name source (bridge) provides one
    float       volume = 1.0f;   // linear 0..2 (1.0 = 100 %)
    bool        muted  = false;  // locally muted
    bool        speaking = false; // computed in snapshot()
    int64_t     lastSpokeMs = 0;
    bool        inGroup = false;
};

// Per-player state: names, local volume, local mute, speaking indicator.
// Volumes and mutes persist in a small text file (one player per line).
class PlayerRegistry {
public:
    void setStorage(std::filesystem::path file);
    void load();
    void save();

    // Called from the network thread for every received voice packet.
    void markSpeaking(net::Uuid const& id, bool group);

    void  setName(net::Uuid const& id, std::string const& name);
    void  setVolume(net::Uuid const& id, float volume);
    void  setMuted(net::Uuid const& id, bool muted);
    float effectiveVolume(net::Uuid const& id); // 0 if muted
    float volume(net::Uuid const& id);
    bool  muted(net::Uuid const& id);

    // Sorted by name/id. Includes everyone seen this session plus saved entries.
    std::vector<PlayerEntry> snapshot();

    bool anySpeaking();

    static std::string displayName(PlayerEntry const& p);

private:
    PlayerEntry& entry(net::Uuid const& id); // mMutex held

    std::mutex                                                   mMutex;
    std::unordered_map<net::Uuid, PlayerEntry, net::UuidHash>    mPlayers;
    std::filesystem::path                                        mFile;
    bool                                                         mDirty = false;
};

} // namespace levi_voicechat::voice
