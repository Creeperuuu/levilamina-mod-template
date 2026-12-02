#include "audio/Devices.h"

#include "audio/WasapiCommon.h"

namespace levi_music::audio {

std::vector<OutputDevice> listOutputDevices() {
    std::vector<OutputDevice> out;
    for (auto const& d : listAudioDevices(eRender)) out.push_back({wideToUtf8(d.id), d.name});
    return out;
}

} // namespace levi_music::audio
