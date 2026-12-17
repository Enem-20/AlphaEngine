#include "FrameScheduler.hpp"

namespace Alpha::Engine::detail {

const Behaviour* Plugin::find(std::string_view type) const noexcept {
    for (std::size_t i = 0; i < api->behaviourCount; ++i)
        if (type == api->behaviours[i].type) return &api->behaviours[i];
    return nullptr;
}

const Behaviour* ModuleRegistry::findBehaviour(std::string_view type) const noexcept {
    for (const auto& [_, plugin] : plugins)
        if (auto* behaviour = plugin->find(type)) return behaviour;
    return nullptr;
}

Status ModuleRegistry::validate(const Plugin& candidate) const {
    const auto& path = candidate.source;
    const auto& api = *candidate.api;
    const std::string name = api.name;
    for (const auto& [key, plugin] : plugins) {
        if (key == name) {
            if (plugin->api->resources && !api.resources)
                return fail("Replacement omits the resource provider");
            if (plugin->api->service<WindowProvider>() && !api.service<WindowProvider>())
                return fail("Replacement omits the window provider");
            continue;
        }
        if (!path.empty() && plugin->source == path)
            return fail("Module name changed at the same path");
        if (api.resources && plugin->api->resources)
            return fail("Resource provider already registered");
        if (api.service<WindowProvider>() && plugin->api->service<WindowProvider>())
            return fail("Window provider already registered");
        for (std::size_t i = 0; i < api.behaviourCount; ++i)
            if (plugin->find(api.behaviours[i].type))
                return fail(std::string("Behaviour registered by another module: ") +
                            api.behaviours[i].type + " in " + key);
    }

    return {};
}

void FrameScheduler::rebuild(const ModuleRegistry& modules) {
    for (auto& list : updates_) list.clear();
    processors_.clear();
    languages_.clear();
    for (const auto& [_, plugin] : modules.entries())
        if (auto* api = plugin->api->service<ScriptProvider>(); api && api->dispatch)
            languages_.emplace_back(api, plugin->state);
    for (const auto& [_, plugin] : modules.entries())
        if (plugin->api->update)
            updates_[static_cast<std::size_t>(plugin->api->phase)].push_back(plugin.get());
    for (auto phase : {Phase::BeforeUpdate, Phase::AfterUpdate, Phase::Layout, Phase::MainThread})
        for (const auto& [_, plugin] : modules.entries())
            if (plugin->api->process && plugin->api->phase == phase) processors_.push_back(plugin.get());
}

}
