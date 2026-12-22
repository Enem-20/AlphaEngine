#include "ModuleReloader.hpp"
#include "graphics/WindowHandoff.hpp"
#include "resources/ResourceRegistry.hpp"
#include "scene/SceneStore.hpp"

namespace Alpha::Engine::detail {

void ModuleReloader::rebuild() {
    services.publish(modules);
    scheduler.rebuild(modules);
}

#if ALPHA_WATCH_MODULES
Status ModuleReloader::poll(bool policyChanged, bool observeOnly) {
    return watcher.poll(settings.policy(), policyChanged,
        [this](const char* text) { host.log(host.context, text); },
        [this](const fs::path& path, Stamp stamp, Observation* entry) {
            return load(path, stamp, entry);
        }, observeOnly);
}
#endif

Status ModuleReloader::builtin(ModuleEntry entry, ModuleApiEntry api) {
    if (auto status = access.requireOwner(); !status) return status;
    RuntimeAccess::ModuleChange operation(access);
    auto candidate = ModuleLoader::builtin(entry, api);
    if (!candidate) return std::unexpected(std::move(candidate).error());
    return install(std::move(*candidate), {});
}

#if ALPHA_DYNAMIC_MODULES
Status ModuleReloader::load(const fs::path& path, Stamp stamp, Observation* automatic) {
    if (auto status = access.requireOwner(); !status) return status;
    RuntimeAccess::ModuleChange operation(access);
    auto opened = ModuleLoader::open(path, stamp);
    if (!opened) return std::unexpected(std::move(opened).error());
    auto candidate = std::move(*opened);
    if (automatic && !settings.policy().moduleEnabled(candidate->api->name)) {
        automatic->module = candidate->api->name;
        automatic->pending.reset();
        return {};
    }
    return install(std::move(candidate), stamp);
}
#endif

Status ModuleReloader::install(std::shared_ptr<Plugin> candidate, [[maybe_unused]] Stamp stamp) {
    [[maybe_unused]] const auto& path = candidate->source;
    const auto& api = *candidate->api;
    if (auto status = bindings.check(api); !status) return status;
    const std::string name = api.name;
    if (auto status = modules.validate(*candidate); !status) return status;
    auto* previousPlugin = modules.find(name);
    auto prepared = resources.prepare(previousPlugin, candidate);
    if (!prepared) return std::unexpected(std::move(prepared).error());

    WindowHandoff handoff{windows, host, settings, *candidate, previousPlugin};
    if (api.create) {
        auto initialized = withModuleErrors(errors, [&]() -> Status {
            candidate->state = api.create(&host);
            if (!candidate->state) return fail("Initialization failed");
            return {};
        });
        if (!initialized) return fail(name + ": " + initialized.error());
    }

    SceneStore::Replacements staged;
    auto restored = withModuleErrors(errors, [&]() -> Status {
        auto result = scene.stage(host, previousPlugin, *candidate);
        if (!result) return std::unexpected(std::move(result).error());
        staged = std::move(*result);
        return {};
    });
    if (!restored) return restored;
#if ALPHA_DOCUMENT_FORMATS
    const auto previous = previousPlugin ? previousPlugin->api->sections() : std::span<const SettingsSection>{};
    if (auto result = settings.replace(previous, api.sections(), candidate->state); !result)
        return fail(name + ": " + result.error());
#endif
    if (previousPlugin) {
#if ALPHA_WATCH_MODULES
        if (previousPlugin->source != path) watcher.disable(previousPlugin->source);
#endif
        scene.detach(*previousPlugin);
    }
    if (*prepared) resources.publish(std::move(**prepared));
    const bool changedBindings = candidate->hasBindings() || (previousPlugin && previousPlugin->hasBindings());
    modules.replace(std::move(candidate));
    rebuild();
    handoff.commit();
    if (changedBindings) bindings.refresh();
    scene.attach(std::move(staged));
#if ALPHA_WATCH_MODULES
    watcher.loaded(path, stamp, name);
#endif
    return {};
}

Status ModuleReloader::unload(std::string_view name) {
    if (auto status = access.requireOwner(); !status) return status;
    RuntimeAccess::ModuleChange operation(access);
    auto* plugin = modules.find(name);
    if (!plugin) return fail("Unknown module: " + std::string(name));
    auto prepared = resources.prepare(plugin, nullptr);
    if (!prepared) return std::unexpected(std::move(prepared).error());
    const bool changedBindings = plugin->hasBindings();
#if ALPHA_DOCUMENT_FORMATS
    if (auto status = settings.replace(plugin->api->sections(), {}, nullptr); !status) return status;
#endif
#if ALPHA_WATCH_MODULES
    watcher.disable(plugin->source);
#endif
    scene.detach(*plugin);
    if (plugin->api->service<WindowProvider>()) windows.disconnect();
    if (*prepared) resources.publish(std::move(**prepared));
    modules.erase(name);
    rebuild();
    if (changedBindings) bindings.refresh();
    return {};
}

}
