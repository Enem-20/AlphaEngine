#pragma once

#include "FrameScheduler.hpp"
#include "ServiceRegistry.hpp"
#include "ModuleWatcher.hpp"
#include <atomic>
#include <memory>
#include <vector>

namespace Alpha::Engine::detail {

class SceneStore;
class ResourceRegistry;
class SettingsState;
class WindowRegistry;

struct ModuleErrors {
    std::string closedErrors;
    std::atomic<std::string*> moduleError{&closedErrors};
};

template<class F>
Status withModuleErrors(ModuleErrors& errors, F&& operation) {
    auto* closed = &errors.closedErrors;
    if (!errors.moduleError.compare_exchange_strong(closed, nullptr))
        return fail("Recursive module operation");
    auto status = operation();
    std::unique_ptr<std::string> reported(errors.moduleError.exchange(&errors.closedErrors));
    if (reported) return fail(std::move(*reported));
    return status;
}

struct BindingRegistry {
    const Host& host;
    const ModuleRegistry& modules;
    std::vector<NativeExports> nativeModules;
    std::vector<NativeService> services;
    fs::path luaHints;
    std::uint64_t bindingRevision = 1;

    Status check(const Module&) const;
    void refresh();
    void syncLuaHints() const;
};

struct ModuleReloader {
    const Host& host;
    SettingsState& settings;
    WindowRegistry& windows;
    ResourceRegistry& resources;
    SceneStore& scene;
    BindingRegistry& bindings;
    ModuleErrors& errors;
    ModuleRegistry& modules;
    ServiceRegistry& services;
    FrameScheduler& scheduler;
    ModuleWatcher& watcher;
    bool busy_{};
    struct Operation {
        bool& active;
        explicit Operation(bool& flag) : active(flag) { active = true; }
        ~Operation() { active = false; }
    };
    void rebuild();
#if ALPHA_WATCH_MODULES
    Status poll(bool policyChanged, bool observeOnly = false);
#endif
    Status install(std::shared_ptr<Plugin>, Stamp);
    Status unload(std::string_view);
#if ALPHA_DYNAMIC_MODULES
    Status load(const fs::path&, Stamp, Observation* automatic = nullptr);
#endif
};

}
