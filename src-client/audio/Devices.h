#pragma once

#include <string>
#include <vector>

namespace levi_music::audio {

struct OutputDevice {
    std::string id;   // UTF-8 form of the WASAPI endpoint ID; this is what config.json stores
    std::string name; // UTF-8 friendly name
};

// Playback devices (speakers / headphones). Kept separate from WasapiCommon.h so UI code does not have to
// include the Windows audio headers next to the Minecraft ones.
std::vector<OutputDevice> listOutputDevices();

} // namespace levi_music::audio
