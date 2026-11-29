#pragma once

#include <array>
#include <string>

#include "net/Uuid.h"

namespace levi_voicechat::net {

// Mirror of Simple Voice Chat's SecretPacket (compatibility version 21).
struct ConnectionInfo {
    std::array<uint8_t, 16> secret{};
    Uuid                    connectionId;
    int                     serverPort = 0;
    Uuid                    playerUuid;
    int                     codec = 0; // 0 VOIP, 1 AUDIO, 2 RESTRICTED_LOWDELAY
    int                     mtuSize = 1024;
    double                  voiceChatDistance = 48.0;
    int                     keepAliveMs = 1000;
    bool                    groupsEnabled = true;
    std::string             voiceHost; // may be empty: caller falls back to the game server host
    bool                    allowRecording = true;

    // Parses the raw SecretPacket payload. Returns an empty string on success, else an error.
    static std::string fromSecretPacketBytes(uint8_t const* data, size_t n, ConnectionInfo& out);

    // Connection string: "svc:" + base64(raw SecretPacket payload). A bridge/extension or a
    // tool that captured the plugin message produces it; the player pastes it into the GUI/config.
    static std::string fromConnectionString(std::string const& s, ConnectionInfo& out);
};

} // namespace levi_voicechat::net
