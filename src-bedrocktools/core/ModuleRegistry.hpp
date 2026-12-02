#pragma once

#include "Module.hpp"

#include <map>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

namespace bedrock_tools {

struct Draw; // render/HudRenderer.hpp

// PC port of BedrockTools' ModuleRegistry (Android original: src/modules/ModuleRegistry.cpp).
class ModuleRegistry {
public:
    static ModuleRegistry& get();

    template <class T, class... Args>
    T& emplace(Args&&... args) {
        auto  m  = std::make_unique<T>(std::forward<Args>(args)...);
        auto* pm = m.get();
        mView.push_back(std::move(m));
        mById[pm->moduleId] = pm;
        return *pm;
    }

    Module*        find(std::string_view id) const;
    auto const&    modules() const { return mView; }
    bool           anyEnabled() const;
    bool           onKey(int vk, bool down); // returns true if a module consumed the key
    void           onFrame(Draw& draw, float ox, float oy, float sw, float sh);
    void           loadConfig(nlohmann::json const& j);
    nlohmann::json saveConfig() const;

private:
    std::vector<std::unique_ptr<Module>>          mView;
    std::map<std::string, Module*, std::less<>>   mById;
};

} // namespace bedrock_tools
