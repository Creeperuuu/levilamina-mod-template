#include "core/ModuleRegistry.hpp"

namespace bedrock_tools {

ModuleRegistry& ModuleRegistry::get() {
    static ModuleRegistry registry;
    return registry;
}

Module* ModuleRegistry::find(std::string_view id) const {
    auto it = mById.find(id);
    return it == mById.end() ? nullptr : it->second;
}

bool ModuleRegistry::anyEnabled() const {
    for (auto const& m : mView)
        if (m->enabled) return true;
    return false;
}

bool ModuleRegistry::onKey(int vk, bool down) {
    bool consumed = false;
    for (auto const& m : mView)
        if (m->enabled && m->onToggleKey(vk, down)) consumed = true;
    return consumed;
}

void ModuleRegistry::onFrame(Draw& draw, float ox, float oy, float sw, float sh) {
    for (auto const& m : mView)
        if (m->enabled) {
            try {
                m->onFrame(draw, ox, oy, sw, sh);
            } catch (...) {
            }
        }
}

void ModuleRegistry::loadConfig(nlohmann::json const& j) {
    if (!j.contains("modules") || !j["modules"].is_object()) return;
    for (auto& [id, value] : j["modules"].items()) {
        if (auto* m = find(id)) {
            try {
                m->loadConfig(value);
            } catch (...) {
            }
        }
    }
}

nlohmann::json ModuleRegistry::saveConfig() const {
    nlohmann::json mods = nlohmann::json::object();
    for (auto const& m : mView) {
        nlohmann::json entry = nlohmann::json::object();
        m->saveConfig(entry);
        mods[m->moduleId] = entry;
    }
    return mods;
}

} // namespace bedrock_tools
