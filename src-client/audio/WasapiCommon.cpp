#include "audio/WasapiCommon.h"

namespace levi_music::audio {

WAVEFORMATEX makePcmFormat() {
    WAVEFORMATEX f{};
    f.wFormatTag      = WAVE_FORMAT_PCM;
    f.nChannels       = Channels;
    f.nSamplesPerSec  = SampleRate;
    f.wBitsPerSample  = 16;
    f.nBlockAlign     = Channels * 2;
    f.nAvgBytesPerSec = SampleRate * Channels * 2;
    f.cbSize          = 0;
    return f;
}

std::string wideToUtf8(std::wstring const& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? (size_t)n : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring utf8ToWide(std::string const& s) {
    if (s.empty()) return {};
    int          n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n > 0 ? (size_t)n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

static ComPtr<IMMDeviceEnumerator> makeEnumerator() {
    ComPtr<IMMDeviceEnumerator> e;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&e));
    return e;
}

static std::wstring deviceId(IMMDevice* dev) {
    LPWSTR raw = nullptr;
    if (FAILED(dev->GetId(&raw)) || !raw) return {};
    std::wstring id = raw;
    CoTaskMemFree(raw);
    return id;
}

std::vector<AudioDeviceInfo> listAudioDevices(EDataFlow flow) {
    ComScope                     com;
    std::vector<AudioDeviceInfo> out;
    auto                         en = makeEnumerator();
    if (!en) return out;

    std::wstring defaultId;
    {
        ComPtr<IMMDevice> def;
        if (SUCCEEDED(en->GetDefaultAudioEndpoint(flow, eConsole, &def)) && def) defaultId = deviceId(def.Get());
    }

    ComPtr<IMMDeviceCollection> col;
    if (FAILED(en->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &col)) || !col) return out;
    UINT count = 0;
    col->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> dev;
        if (FAILED(col->Item(i, &dev)) || !dev) continue;
        AudioDeviceInfo info;
        info.id        = deviceId(dev.Get());
        info.isDefault = info.id == defaultId;
        ComPtr<IPropertyStore> props;
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
            PROPVARIANT v;
            PropVariantInit(&v);
            if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal)
                info.name = wideToUtf8(v.pwszVal);
            PropVariantClear(&v);
        }
        out.push_back(std::move(info));
    }
    return out;
}

ComPtr<IMMDevice> openDevice(EDataFlow flow, std::wstring const& id) {
    auto              en = makeEnumerator();
    ComPtr<IMMDevice> dev;
    if (!en) return dev;
    if (id.empty()) en->GetDefaultAudioEndpoint(flow, eConsole, &dev);
    else en->GetDevice(id.c_str(), &dev);
    return dev;
}

} // namespace levi_music::audio
