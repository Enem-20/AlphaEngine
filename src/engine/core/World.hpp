#pragma once

#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/detail/ObjectCreations.hpp>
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
    RuntimeAccess access;
    const Config config;
    std::atomic_bool quit{};
    std::uint64_t appliedPolicy{};
    Jobs jobs;
    WindowRegistry windows{quit};
    SettingsState settings{config, windows, jobs, access};
    SharedOwner sharedOwner;
    ResourceRegistry resources;
    RuntimeProfile profile;
    Host host;
    std::vector<OverlayQuad> overlay;
    bool layingOut{};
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
    struct GameScope {
        std::vector<Codecs::iterator> codecs;
        SceneResources cache;
        std::unique_ptr<FrameLayers<RuntimeResources>> layers;
        std::unique_ptr<FrameLayers<RuntimeResources>> preview;
        std::vector<Plugin*> background;
        bool hidden{};
        void* context{};
        bool (*owns)(void*, std::uint64_t){};
    };
    std::unique_ptr<GameScope> gameScope;
    const ComponentFactory* gameComponents{};
    SceneStore scene;
    ObjectCreations<std::uint64_t> creations;
    SaveConnection saveExtension;
    ModuleReloader reloader{host, settings, windows, resources, scene, bindings, errors,
                            modules, services, scheduler, watcher, access};
    static Status dispatch(void*, std::size_t, ParallelTask, void*, std::size_t) noexcept;
    World(Config config, Jobs pool);
    ~World();
    Status shutdown(SceneCleanup cleanup = {});
    Status requireOwner() const { return access.requireOwner(); }
    Result<GameCapabilities> graphics() const;
    Result<const Codecs::value_type*> registerCodec(ComponentCodec codec);
    Status resolveComponent(std::string& type);
    Status update(float dt, FrameUpdate update);
    Status advanceScripts(float dt, GameInput input);
    Status runFrame(float dt, FrameUpdate update);
    Status presentFrame(float dt);
    Status prepareLayers(GameInput input);
};

}
