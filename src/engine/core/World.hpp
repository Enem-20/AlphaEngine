#pragma once

#include <Alpha/Engine/Runtime.hpp>
#include "modules/ModuleReloader.hpp"
#include "resources/ResourceRegistry.hpp"
#include "scene/SceneStore.hpp"
#include "core/SettingsState.hpp"
#include "graphics/WindowRegistry.hpp"
#include <atomic>
#include <chrono>
#include <map>
#include <shared_mutex>
#include <span>
#include <thread>
#include <vector>

namespace Alpha::Engine::detail {

Result<std::string_view> savePayload(std::string_view bytes);
Status validateWorkers(std::size_t workers);
Status validateMsaa(std::uint32_t samples);
const NativeApi* coreApi() noexcept;

bool readResource(void*, const char*, Receive, void*) noexcept;
const AssetSchema* assetSchema(const AssetView*) noexcept;
bool loadAsset(void*, const char*, const char*, AssetView*, char*, std::size_t) noexcept;
std::uint64_t assetEpoch(void*) noexcept;

struct World {
    const std::thread::id owner = std::this_thread::get_id();
    const Config config;
    std::atomic_bool quit{};
    std::uint64_t appliedPolicy{};
    Jobs jobs;
    WindowRegistry windows{quit};
    SettingsState settings{config, windows, jobs};
    SharedOwner sharedOwner;
    ResourceRegistry resources;
    Host host;
    std::vector<OverlayQuad> overlay;
    bool layingOut{}, ticking{}, stopped{};
    std::unique_ptr<FrameLayers<RuntimeResources>> layers;

    ModuleErrors errors;
    ModuleRegistry modules;
    ServiceRegistry services;
    FrameScheduler scheduler;
    ModuleWatcher watcher;
    BindingRegistry bindings{host, modules};
    std::atomic<std::string*> pendingScene{};
    bool acceptingScene = false;
    Codecs codecs;
    const ComponentFactory* gameComponents{};
    SceneStore scene;
    ModuleReloader reloader{host, settings, windows, resources, scene, bindings, errors,
                            modules, services, scheduler, watcher};
    static Status dispatch(void*, std::size_t, ParallelTask, void*, std::size_t) noexcept;
    World(Config config, Jobs pool);
    ~World();
    Status shutdown();
    Status requireOwner() const;
    Result<const Codecs::value_type*> registerCodec(ComponentCodec codec);
    Status resolveComponent(std::string_view type);
    Status update(float dt, FrameUpdate update);
    Status runFrame(float dt, FrameUpdate update);
    Status prepareLayers();
};

}
