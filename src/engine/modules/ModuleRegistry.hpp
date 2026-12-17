#pragma once

#include "Library.hpp"
#include <map>
#include <memory>
#include <utility>

namespace Alpha::Engine::detail {

struct Plugin {
    fs::path source;
    std::shared_ptr<Library> library = std::make_shared<Library>();
    const Module* api{};
    void* state = nullptr;

    explicit Plugin(const fs::path& path) : source(path) {}
    void destroyState() noexcept {
        if (state) api->destroy(std::exchange(state, nullptr));
    }
    ~Plugin() { destroyState(); }
    bool hasBindings() const noexcept { return api->bindings || api->engine || api->settings; }
    const Behaviour* find(std::string_view type) const noexcept;
};

namespace ModuleLoader {
    Result<std::shared_ptr<Plugin>> builtin(ModuleEntry, ModuleApiEntry);
#if ALPHA_DYNAMIC_MODULES
    Result<std::shared_ptr<Plugin>> open(const fs::path&, Stamp);
#endif
}

class ModuleRegistry {
    std::map<std::string, std::shared_ptr<Plugin>, std::less<>> plugins;
public:
    const auto& entries() const noexcept { return plugins; }
    Plugin* find(std::string_view name) const noexcept {
        const auto it = plugins.find(name);
        return it == plugins.end() ? nullptr : it->second.get();
    }
    void replace(std::shared_ptr<Plugin> plugin) {
        const auto* name = plugin->api->name;
        plugins.insert_or_assign(name, std::move(plugin));
    }
    void erase(std::string_view name) { plugins.erase(plugins.find(name)); }
    void clear() { plugins.clear(); }
    Status validate(const Plugin&) const;
    const Behaviour* findBehaviour(std::string_view type) const noexcept;
    template<class T, class Predicate>
    bool provides(Predicate matches) const {
        for (const auto& [_, plugin] : plugins)
            if (const auto* table = plugin->api->service<T>(); table && matches(*table)) return true;
        return false;
    }
};

}
