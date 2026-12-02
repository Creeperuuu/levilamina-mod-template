#include "entry/BedrockToolsMod.hpp"
#include "core/ModuleRegistry.hpp"
#include "menu/SettingsWindow.hpp"
#include "modules/HudModules.hpp"
#include "render/HudRenderer.hpp"

#include <ll/api/mod/RegisterHelper.h>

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

    // Keys are handled by the settings window thread (GetAsyncKeyState polling, the proven
    // Levi Music mechanism): the menu key toggles the window, module keybinds toggle
    // modules, and the keystrokes HUD tracks W/A/S/D directly.
    menuWindow().setMenuKey(mMenuKey);
    menuWindow().start();
    getSelf().getLogger().info("BedrockTools (PC port) ready - press the menu key to open settings");
    return true;
}

bool BedrockToolsMod::disable() {
    mEnabled.store(false);
    menuWindow().stop();
    HudRenderer::get().stop();
    saveConfigNow();
    return true;
}

} // namespace bedrock_tools

LL_REGISTER_MOD(bedrock_tools::BedrockToolsMod, bedrock_tools::BedrockToolsMod::getInstance());
