#pragma once

#include "Library.hpp"
#include <Alpha/Engine/HotReload.hpp>
#if ALPHA_NATIVE_WATCH
#include "Watch.hpp"
#endif
#include <chrono>
#include <concepts>
#include "core/WorldOperations.hpp"
#include <map>

namespace Alpha::Engine::detail {

struct Observation {
    std::optional<Stamp> loaded;
    std::optional<Stamp> pending;
    std::chrono::steady_clock::time_point retry{};
    bool disabled = false;
    std::string module;
};

class ModuleWatcher {
#if ALPHA_WATCH_MODULES
    std::map<fs::path, Observation> files;
    fs::path directory;
    Status scan();
    std::optional<Stamp> ready(const fs::path&, Observation&, const HotReloadSettings&, bool) const;
    void finishScan(bool failed);
#  if ALPHA_NATIVE_WATCH
    std::optional<ResourceWatch> moduleWatch;
    bool pendingScan{};
#  endif
#endif

public:
#if ALPHA_WATCH_MODULES
    void disable(const fs::path& path) { if (!path.empty()) files[path].disabled = true; }
    void loaded(const fs::path& path, Stamp stamp, const std::string& name) {
        if (!path.empty()) files[path] = {stamp, {}, {}, false, name};
    }
    void watch(fs::path);
    template<std::invocable<const char*> Log, class Reload>
    requires std::invocable<Reload, const fs::path&, Stamp, Observation*>
    Status poll(const HotReloadSettings& policy, [[maybe_unused]] bool policyChanged,
                Log log, Reload reload, bool observeOnly) {
        if (!policy.enabled || !policy.modules) return {};
#if ALPHA_NATIVE_WATCH
        if (!observeOnly && moduleWatch && !moduleWatch->changed() && !pendingScan && !policyChanged)
            return {};
        pendingScan = false;
#endif
        auto result = scan();
        for (auto& [path, entry] : files) {
            auto now = ready(path, entry, policy, observeOnly);
            if (!now) continue;
            if (auto loaded = reload(path, *now, &entry); loaded) {
                if (entry.loaded == now) log(("Loaded " + utf8(path.filename())).c_str());
            } else {
                auto message = utf8(path.filename()) + ": " + loaded.error();
                if (result) result = fail(std::move(message));
                else log(message.c_str());
                entry.retry = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            }
        }
        finishScan(!result);
        return result;
    }
#endif
};

}
