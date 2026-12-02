#pragma once

// PC port of BedrockTools' Module base class (Android original: src/modules/Module.hpp).
// Modules flip between masterEnabled && keybindActive, persist themselves as JSON and are
// driven by the registry (frame draw, key events, config).

#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace bedrock_tools {

class Module {
public:
    const char* name;
    const char* description;
    std::string moduleId;
    bool masterEnabled  = false;
    bool keybindActive  = true;
    bool enabled        = false;
    int  keybind        = 0; // Windows virtual-key code, 0 = no keybind
    int  corner         = 0; // 0 top-left, 1 top-right, 2 bottom-left, 3 bottom-right (HUD modules)

    Module(const char* n, const char* d) : name(n), description(d), moduleId(std::string("bedrocktools.") + n) {}
    virtual ~Module() = default;

    virtual void onEnable()  {}
    virtual void onDisable() {}
    // Called once per frame while enabled, on the render thread. Draw HUD content through the
    // hud renderer passed to the registry (see HudRenderer).
    virtual void onFrame(struct Draw& draw, float ox, float oy, float sw, float sh) { (void)draw; (void)ox; (void)oy; (void)sw; (void)sh; }
    virtual void onKey(int vk, bool down) {}

    void setMasterEnabled(bool state) {
        if (masterEnabled == state) return;
        masterEnabled = state;
        updateEnabledState();
    }

    void setKeybindActive(bool state) {
        if (keybindActive == state) return;
        keybindActive = state;
        updateEnabledState();
    }

    void updateEnabledState() {
        bool const newState = masterEnabled && keybindActive;
        if (newState != enabled) {
            enabled = newState;
            if (enabled) onEnable();
            else onDisable();
        }
    }

    // A key-press that belongs to this module (its toggle keybind). Consumed when the module's
    // keybind matches, so the menu does not treat it as a shortcut.
    bool onToggleKey(int vk, bool down) {
        if (keybind == 0 || vk != keybind) return false;
        if (down) setKeybindActive(!keybindActive);
        return true;
    }

    virtual void loadConfig(nlohmann::json const& j) {
        if (j.contains("masterEnabled")) masterEnabled = j["masterEnabled"].get<bool>();
        if (j.contains("keybindActive")) keybindActive = j["keybindActive"].get<bool>();
        if (j.contains("keybind")) keybind = j["keybind"].get<int>();
        if (j.contains("corner")) corner = j["corner"].get<int>();
        updateEnabledState();
    }

    virtual void saveConfig(nlohmann::json& j) const {
        j["masterEnabled"] = masterEnabled;
        j["keybindActive"] = keybindActive;
        j["keybind"]       = keybind;
        j["corner"]        = corner;
    }
};

} // namespace bedrock_tools
