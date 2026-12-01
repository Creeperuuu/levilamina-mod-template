#pragma once

// Windows only. Include order matters: initguid.h before the devpkey header
// so the PKEY_* constants are defined (they are selectany, safe across TUs).
#include <windows.h>

#include <initguid.h>

#include <audioclient.h>
#include <mmdeviceapi.h>

#include <functiondiscoverykeys_devpkey.h>

#include <wrl/client.h>

#include <string>
#include <vector>

#include "audio/AudioFormat.h"

namespace levi_music::audio {

using Microsoft::WRL::ComPtr;

struct AudioDeviceInfo {
    std::wstring id;
    std::string  name; // UTF-8
    bool         isDefault = false;
};

// RAII COM apartment for the current thread (MTA).
class ComScope {
public:
    ComScope() : mInit(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {}
    ~ComScope() {
        if (mInit) CoUninitialize();
    }
    ComScope(ComScope const&)            = delete;
    ComScope& operator=(ComScope const&) = delete;

private:
    bool mInit;
};

// 48 kHz, stereo, 16-bit PCM (shared-mode WASAPI converts to the device mix format).
WAVEFORMATEX makePcmFormat();

std::string  wideToUtf8(std::wstring const& w);
std::wstring utf8ToWide(std::string const& s);

// flow: eCapture (microphones) or eRender (speakers/headphones).
std::vector<AudioDeviceInfo> listAudioDevices(EDataFlow flow);

// Empty id = default device.
ComPtr<IMMDevice> openDevice(EDataFlow flow, std::wstring const& id);

} // namespace levi_music::audio
