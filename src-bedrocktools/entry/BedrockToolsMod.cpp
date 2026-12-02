#include "entry/BedrockToolsMod.hpp"
#include "core/ModuleRegistry.hpp"
#include "menu/SettingsWindow.hpp"
#include "modules/HudModules.hpp"
#include "render/HudRenderer.hpp"

#include <ll/api/event/EventBus.h>
#include <ll/api/event/input/KeyInputEvent.h>
#include <ll/api/mod/RegisterHelper.h>
#include <ll/api/service/TargetedBedrock.h>

#include <mc/client/game/ClientInstance.h>

#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

#include <windows.h>

namespace bedrock_tools {
namespace {

nlohmann::json readConfig(std::filesystem::path const& file) {
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) return nlohmann::json::object();
    std::ifstream f(file);
    if (!f) return nlohmann::json::object();
    auto j = nlohmann::json::parse(f, nullptr, false);
    return j.is_discarded() ? nlohmann::json::object() : j;
}

void writeConfig(std::filesystem::path const& file, nlohmann::json const& j) {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream f(file, std::ios::trunc);
    if (f) f << j.dump(2);
}

SettingsWindow& menuWindow() {
    static SettingsWindow w;
    return w;
}

} // namespace

BedrockToolsMod& BedrockToolsMod::getInstance() {
    static BedrockToolsMod mod;
    return mod;
}

void BedrockToolsMod::saveConfigNow() {
    try {
        nlohmann::json j       = nlohmann::json::object();
        j["modules"]           = ModuleRegistry::get().saveConfig();
        j["menuKey"]           = mMenuKey;
        writeConfig(getSelf().getDataDir() / "bedrocktools.json", j);
    } catch (...) {
    }
}

bool BedrockToolsMod::load() {
    registerHudModules();
    auto j = readConfig(getSelf().getDataDir() / "bedrocktools.json");
    try {
        if (j.contains("menuKey")) mMenuKey = j["menuKey"].get<int>();
    } catch (...) {}
    ModuleRegistry::get().loadConfig(j);
    return true;
}

bool BedrockToolsMod::enable() {
    HudRenderer::get().start();
    registerRenderArm();
    mEnabled.store(true);

    mKeyListener = ll::event::EventBus::getInstance().emplaceListener<ll::event::KeyInputEvent>(
        [this](ll::event::KeyInputEvent& ev) {
            int const vk     = ev.keyCode();
            bool const down  = ev.isDown();
            if (vk == mMenuKey && down) {
                if (HWND hwnd = FindWindowW(L"BedrockToolsSettings", nullptr)) {
                    WINDOWPLACEMENT wp{sizeof(wp)};
                    GetWindowPlacement(hwnd, &wp);
                    ShowWindow(hwnd, wp.showCmd == SW_SHOWMINIMIZED ? SW_RESTORE : SW_SHOW);
                    SetForegroundWindow(hwnd);
                }
                return;
            }
            if (ModuleRegistry::get().onKey(vk, down)) return;
            auto            ref    = ll::service::getClientInstance();
            ClientInstance* client = ref.has_value() ? &ref.value() : nullptr;
            if (client && client->getLocalPlayer()) {
                // feed the keystrokes module regardless of its toggle state so the boxes
                // reflect the real keys whenever the module is enabled
                if (auto* m = ModuleRegistry::get().find("bedrocktools.Keystrokes")) m->onKey(vk, down);
            }
        },
        ll::event::EventPriority::Normal,
        ll::mod::NativeMod::current()
    );

    menuWindow().start();
    getSelf().getLogger().info("BedrockTools (PC port) ready - press the menu key to open settings");
    return true;
}

bool BedrockToolsMod::disable() {
    mEnabled.store(false);
    if (mKeyListener) {
        ll::event::EventBus::getInstance().removeListener(mKeyListener);
        mKeyListener = nullptr;
    }
    menuWindow().stop();
    HudRenderer::get().stop();
    saveConfigNow();
    return true;
}

} // namespace bedrock_tools

LL_REGISTER_MOD(bedrock_tools::BedrockToolsMod, bedrock_tools::BedrockToolsMod::getInstance());
