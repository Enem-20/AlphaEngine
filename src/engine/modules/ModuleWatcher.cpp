#include "ModuleWatcher.hpp"

namespace Alpha::Engine::detail {

#if ALPHA_WATCH_MODULES
void ModuleWatcher::watch(fs::path path) {
    directory = std::move(path);
    if (!directory.has_filename()) directory = directory.parent_path();
#if ALPHA_NATIVE_WATCH
    moduleWatch.emplace(directory, false);
#endif
}

Status ModuleWatcher::scan() {
    std::error_code error;
    Status result;
    if (!directory.empty()) {
        for (fs::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
            if (isPluginFile(it->path()) && it->is_regular_file(error)) files.try_emplace(it->path());
        if (error) result = fail("Cannot scan module directory: " + error.message());
    }
    return result;
}

std::optional<Stamp> ModuleWatcher::ready(const fs::path& path, Observation& observation,
                                          const HotReloadSettings& policy, bool observeOnly) const {
    if (observation.disabled || (!directory.empty() && path.parent_path() != directory)) return std::nullopt;
    if (!observation.module.empty() && !policy.moduleEnabled(observation.module)) {
        observation.pending.reset();
        return std::nullopt;
    }
    std::error_code error;
    auto modified = fs::last_write_time(path, error);
    if (error) {
        observation = {};
        return std::nullopt;
    }
    const Stamp now{modified, fs::file_size(path, error)};
    if (error || !now.size || observation.loaded == now) {
        observation.pending.reset();
        return std::nullopt;
    }
    if (observation.pending != now) {
        observation.pending = now;
        observation.retry = {};
        return std::nullopt;
    }
    if (observeOnly) return std::nullopt;
    if (std::chrono::steady_clock::now() < observation.retry) return std::nullopt;
    return now;
}

void ModuleWatcher::finishScan([[maybe_unused]] bool failed) {
#if ALPHA_NATIVE_WATCH
    if (moduleWatch) {
        pendingScan = failed || std::ranges::any_of(files, [&](const auto& item) {
            return !item.second.disabled && item.second.pending && item.first.parent_path() == directory;
        });
    }
#endif
}
#endif

}
