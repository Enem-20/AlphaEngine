#include "World.hpp"
#include "WorldOperations.hpp"
#include "BuiltinComponents.hpp"
#include "graphics/DebugPresentation.hpp"
#include "scene/BuiltinCodec.hpp"
#include <Alpha/Engine/Frame.hpp>
#include <Alpha/Engine/RenderQuality.hpp>
#include <Alpha/Engine/Lighting3D.hpp>
#include <Alpha/Engine/FrameCapture.hpp>
#include <Alpha/Engine/detail/ModuleService.hpp>

#include <algorithm>
#include <cstdio>
#include <new>
#include <utility>

namespace Alpha::Engine {
namespace detail {
namespace {

static_assert(std::atomic_uint64_t::is_always_lock_free);
static_assert(std::atomic<std::string*>::is_always_lock_free);

// A renamed built-in keeps its current runtime ID and only accepts the
// previous ID during save import. The codec checks the actual value layout.
struct ComponentRename {
    std::string_view previous, current;
    const std::type_info* identity;
};

template<binary::ComponentUpgrade T> constexpr ComponentRename renamed() {
    return {T::Previous::type, T::type, &typeid(T)};
}
constexpr ComponentRename renamedBuiltins[]{renamed<RenderQuality>(),renamed<Surface3D>()};

template<class T> void addBuiltin(Codecs& codecs) {
    codecs.emplace(T::type, builtinCodec<T>());
}

#if ALPHA_HAS_STATIC_REFLECTION
template<std::meta::info scope> void addBuiltins(Codecs& codecs) {
    using namespace std::meta;
    static constexpr auto members = std::define_static_array(members_of(scope, access_context::unprivileged()));
    template for (constexpr auto symbol : members) {
        if constexpr (is_type(symbol) && !is_type_alias(symbol) && is_class_type(symbol) &&
                      is_complete_type(symbol) && has_identifier(symbol)) {
            using T = [:symbol:];
            if constexpr (requires { &T::type; })
                if constexpr (std::string_view(componentName<T>()).starts_with("Alpha.")) addBuiltin<T>(codecs);
        }
    }
}
#endif

void log(void* context, const char* text) noexcept {
    if (context) {
        if (auto callback = static_cast<World*>(context)->config.onLog)
            return callback(text ? text : "");
    }
    std::fprintf(stderr, "[AlphaEngine] %s\n", text ? text : "");
}

void reportError(void* context, const char* text) noexcept {
    auto& world = *static_cast<World*>(context);
    if (!world.errors.moduleError.load(std::memory_order_relaxed)) {
        auto* message = new (std::nothrow) std::string(text ? text : "Module error");
        std::string* empty = nullptr;
        if (message && world.errors.moduleError.compare_exchange_strong(empty, message, std::memory_order_release))
            return;
        delete message;
    }
    log(context, text);
}


}

Status World::dispatch(void* context, std::size_t count, ParallelTask task, void* data,
                     std::size_t grain) noexcept {
    if (!task) return fail("Missing parallel task");
    auto callback = [=](std::size_t i) { task(data, i); };
    return static_cast<World*>(context)->jobs.indices(
        count, callback, std::max<std::size_t>(grain, 1), detail::taskKey(task));
}

World::World(Config options, Jobs pool)
    : config(std::move(options)), jobs(std::move(pool)),
      resources(utf8(config.assetRoot), config.resourceMemory),
      host{this, log,
           [](void* world) noexcept { static_cast<World*>(world)->quit = true; },
           {this, dispatch, jobs.workerCount(),
            [](void* world) noexcept { return static_cast<World*>(world)->jobs.workerIndex(); },
            [](void* world) noexcept { return static_cast<World*>(world)->jobs.adaptive(); }},
           readResource, resources.assetRoot.c_str(), config.windowTitle.c_str(),
           config.width, config.height, config.headless,
           [](void* world) noexcept { return static_cast<World*>(world)->resources.nextVersion(); },
           config.graphics,
           reportError, loadAsset, assetEpoch, &windows.service, config.presentMode, &settings.service,
           jobs.workerCount() * 8, sharedOwner.service, config.msaaSamples, &config.resourceMemory, assetSchema,
           [](void* context, std::span<const OverlayQuad> quads) noexcept {
               auto& world = *static_cast<World*>(context);
               if (world.access.onOwner() && world.layingOut)
                   world.overlay.insert(world.overlay.end(), quads.begin(), quads.end());
           },
           [](void* context) noexcept -> std::span<const OverlayQuad> {
               auto& world = *static_cast<World*>(context);
               if (!world.access.onOwner() || world.layingOut) return {};
               return world.overlay;
           }, 0,
           [](void* context, const char* path) noexcept {
               return path && static_cast<World*>(context)->settings.resourceEnabled(path);
           }}, scene(host.objectGroupCount) {
    host.services = services.reader();
    host.gpuProfile = &profile.gpu;
#if ALPHA_HAS_STATIC_REFLECTION
    addBuiltins<^^Alpha::Engine>(codecs);
#  if ALPHA_BUILTIN_UI
    addBuiltins<^^Alpha::Engine::UI>(codecs);
#  endif
#else
#  include "BuiltinComponents.inc"
#endif
    bindings.refresh();
}

Status World::resolveComponent(std::string& type) {
    const ComponentRename* rename{};
    for (const auto& alias : renamedBuiltins) {
        if (type != alias.previous) continue;
        if (rename || codecs.contains(type)) return fail("Conflicting component type: " + type);
        for (auto* entry = gameComponents; entry; entry = entry->next)
            if (entry->type && type == entry->type) return fail("Conflicting component type: " + type);
        rename = &alias;
    }
    if (rename) type = rename->current;
    if (auto it = codecs.find(type); it != codecs.end()) {
        if (rename && *it->second.identity != *rename->identity)
            return fail("Conflicting component type: " + type);
        return {};
    }
    const ComponentFactory* match = nullptr;
    for (auto* entry = gameComponents; entry; entry = entry->next) {
        if (!entry->type || type != entry->type) continue;
        if (match && *match->make().identity != *entry->make().identity)
            return fail("Conflicting component type: " + type);
        match = entry;
    }
    if (!match) return fail("Unknown component: " + type);
    auto codec = match->make();
    if (rename && *codec.identity != *rename->identity) return fail("Conflicting component type: " + type);
    auto added = registerCodec(codec);
    if (!added) return std::unexpected(std::move(added).error());
    return {};
}

World::~World() {
    if (auto status = shutdown(); !status) log(this, status.error().c_str());
}

Status World::shutdown(SceneCleanup cleanup) {
    return access.shutdown([&]() -> Status {
        quit = true;
        auto idle = jobs.close();
        auto packed = cleanup();
        resources.cache.close();
        scene.objects.clear();
        resources.publish({});
#if ALPHA_DOCUMENT_FORMATS
        settings.disconnect();
#endif
        windows.disconnect();
        modules.clear();
        reloader.rebuild();
        return idle ? packed : idle;
    });
}

Result<const Codecs::value_type*> World::registerCodec(ComponentCodec codec) {
    if (auto status = requireOwner(); !status)
        return std::unexpected(std::move(status).error());
    if (!codec.type || !*codec.type) return fail("Empty component type");
    const auto it = codecs.find(std::string_view(codec.type));
    if (it == codecs.end()) {
        auto inserted = codecs.emplace(codec.type, codec).first;
        if (gameScope) gameScope->codecs.push_back(inserted);
        return &*inserted;
    }
    const auto& known = it->second;
    if (*known.identity != *codec.identity ||
        known.size != codec.size || known.alignment != codec.alignment)
        return fail(std::string("Conflicting component type: ") + codec.type);
    return &*it;
}

Status World::update(float dt, FrameUpdate update) {
#ifndef ALPHA_DISABLE_HOT_RELOAD
    auto preferences = settings.poll();
#endif
#if ALPHA_WATCH_MODULES
    auto reload = reloader.poll(appliedPolicy != settings.policyRevision());
#else
    Status reload;
#endif
    services.collect();
    resources.poll(settings.policy().enabled && settings.policy().resources,
                   appliedPolicy != settings.policyRevision());
    appliedPolicy = settings.policyRevision();
    acceptingScene = true;
    auto frame = withModuleErrors(errors, [&] { return runFrame(dt, update); });
    acceptingScene = false;
    auto requests = settings.flush(frame.has_value());
    if (frame && !requests) frame = std::move(requests);
#ifndef ALPHA_DISABLE_HOT_RELOAD
    if (!preferences) {
        if (frame) frame = std::move(preferences);
        else log(this, preferences.error().c_str());
    }
#endif
    if (!frame) {
        if (!reload) log(this, reload.error().c_str());
        return frame;
    }
    return reload;
}

static void simulateObject(ObjectState& object, Object& view, float dt, GameInput input) {
    object.simulating = true;
    for (auto& b : object.behaviours) {
        if (!b->instance) continue;
        const auto revision = object.compositionRevision;
        view.stepInput = input;
        b->instance->tick(view, object.active && b->enabled, dt);
        if (revision != object.compositionRevision) view = object.view();
    }
    const auto revision = object.compositionRevision;
    if (object.scripted || object.retiring) object.componentEvents(dt, input);
    if (object.compositionRevision != revision) view = object.view();
    object.simulating = false;
}

Status World::advanceScripts(float dt, GameInput input) {
    auto zone = FrameProfiler::zone(profile, "Runtime", "Object scripts");
    const auto* costs = layers ? FrameCapture::world(layers->frame) : FrameCapture::world(host.frame);
    if (!costs && !scene.hasScripts(modules)) return {};
    return scene.parallelObjects(jobs, modules, [&](std::size_t i) -> Status {
        auto& object = *scene.objects[i]->state_;
        auto tick = [&] {
            auto view = object.view();
            simulateObject(object, view, dt, input);
        };
        if (costs) costs->measure(object.id, tick);
        else tick();
        return {};
    });
}

Status World::runFrame(float dt, FrameUpdate update) {
    struct FrameCleanup {
        std::vector<OverlayQuad>& overlay;
        ~FrameCleanup() { overlay.clear(); }
    } cleanup{overlay};
    // Object processors run before the presentation frame is published.
    // Choose the fast path once per batch, outside the worker's hot loop.
    const auto* costs = layers ? FrameCapture::world(layers->frame) : FrameCapture::world(host.frame);
    auto visit = [&](auto work) {
        if (!costs) return scene.parallelObjects(jobs, modules, work);
        return scene.parallelObjects(jobs, modules, [&](std::size_t i) -> Status {
            const auto id = scene.objects[i]->state_->id;
            Status result;
            costs->measure(id, [&] { result = work(i); });
            return result;
        });
    };
    if (auto status = scheduler.runPhase(jobs, Phase::BeforeUpdate, dt, profile); !status) return status;
    const auto input = (update.simulate || layers) && !windows.inputMuted()
                         ? desktopInput(host.windows(), 0) : GameInput{};
    if (update.after) {
        if (update.simulate) {
            if (auto status = advanceScripts(dt, input); !status) return status;
        }
        if (auto status = update.after(update.context); !status) return status;
    }
    const bool hidden = gameScope && gameScope->hidden;
    if (hidden) {
        // Keep nonvisual systems running. Build the list once, outside the
        // object loop, since a module can be replaced between two ticks.
        gameScope->background.clear();
        for (auto* p : scheduler.processors())
            if (!p->api->graphicsInfo && p->api->phase != Phase::Layout) gameScope->background.push_back(p);
        if (gameScope->preview)
            if (auto status = gameScope->preview->appendOverlay(); !status) return status;
    } else if (layers) {
        auto zone = FrameProfiler::zone(profile, "Runtime", "Prepare layers");
        if (auto status = prepareLayers(input); !status) return status;
    }
    // A dedicated host has no editor objects. Select the nonvisual processors
    // once so a graphics-only setup can skip the object traversal entirely.
    const auto owns = hidden ? gameScope->owns : nullptr;
    const auto& processors = hidden && !owns ? gameScope->background : scheduler.processors();
    const auto* interpolation = layers ? layers->frame.interpolation() : nullptr;
    const bool simulate = update.simulate && !update.after;
    if (!processors.empty() || (simulate && (costs || scene.hasScripts(modules)))) {
        auto zone = FrameProfiler::zone(profile, "Runtime", simulate ? "Object update" : "Object processing");
        auto status = visit([&](std::size_t i) -> Status {
            auto& object = *scene.objects[i]->state_;
            auto view = object.view();
            if (simulate) simulateObject(object, view, dt, input);
            const bool background = owns && !owns(gameScope->context, object.id);
            for (auto* p : background ? gameScope->background : processors) {
                if (!object.active && p->api->phase != Phase::Layout) continue;
                // Only the graphics processor sees the detached display pose.
                // All other modules operate on the authoritative transform.
                if (interpolation && p->api->graphicsInfo) {
                    if (auto* pose = interpolation->visual(view.id)) {
                        auto visual = view;
                        visual.transform = pose;
                        p->api->process(p->state, &visual, dt);
                        continue;
                    }
                }
                p->api->process(p->state, &view, dt);
            }
            return {};
        });
        if (!status) return status;
    }
    if (auto status = scheduler.runPhase(jobs, Phase::AfterUpdate, dt, profile); !status) return status;
    return presentFrame(dt);
}

Status World::presentFrame(float dt) {
    const bool hidden = gameScope && gameScope->hidden;
    layingOut = true;
    auto status = scheduler.runPhase(jobs, Phase::Layout, dt, profile);
    layingOut = false;
    if (status) {
        auto* extra = host.frame;
        RenderFrame frame{};
        auto* shown = hidden ? gameScope->preview.get() : layers.get();
        if (hidden) host.frame = nullptr;
        if (shown) {
            frame = shown->frame.frame(!hidden && extra ? extra->window : 0);
            host.frame = &frame;
        }
        status = scheduler.runPhase(jobs, Phase::MainThread, dt, profile);
        host.frame = extra;
    }
    return status;
}

Status World::prepareLayers(GameInput input) {
    if (auto status = layers->refresh(RuntimeResources(*this)); !status) return status;
    if (auto status = layers->appendOverlay(); !status) return status;
    auto* extra = host.frame;
    auto target = extra && extra->window ? host.windows().get(extra->window) : host.windows().main();
    const auto width = target ? target->width().value_or(host.width) : host.width;
    const auto height = target ? target->height().value_or(host.height) : host.height;
    if (auto status = layers->paint(width, height, input); !status) return status;
    return extra ? layers->frame.append(*extra) : Status{};
}

}

Result<detail::DesktopHost> detail::DesktopHost::create(Config config, const char* executable,
                                                        const detail::ComponentFactory* components) {
    if (auto status = configureDebugPresentation(config); !status) return fail(status.error());
    if (executable && config.assetRoot.is_relative()) {
        auto bin = executableDirectory(executable);
        if (!bin) return fail(bin.error());
        config.assetRoot = *bin / config.assetRoot;
    }
    if (auto status = config.hotReload.validate(); !status)
        return std::unexpected(std::move(status).error());
#ifdef ALPHA_DISABLE_HOT_RELOAD
    if (config.watchSettings) return fail("Settings watching is disabled in this build");
#endif
    if (auto status = detail::validateWorkers(config.workers); !status)
        return std::unexpected(std::move(status).error());
    if (auto status = detail::validateMsaa(config.msaaSamples); !status)
        return std::unexpected(std::move(status).error());
    if (!config.settingsFile.empty()) {
        auto file = detail::absolutePath(config.settingsFile, false);
        if (!file) return std::unexpected(std::move(file).error());
        config.settingsFile = std::move(*file);
    }
    auto root = detail::absolutePath(config.assetRoot);
    if (!root) return std::unexpected(std::move(root).error());
    config.assetRoot = std::move(*root);
    auto pool = Jobs::create(config.workers);
    if (!pool) return std::unexpected(std::move(pool).error());
    auto world = std::unique_ptr<detail::World>(new (std::nothrow) detail::World(std::move(config), std::move(*pool)));
    if (!world) return fail("Cannot allocate world");
    world->gameComponents = components;
    std::map<std::string_view, const detail::ComponentFactory*> factories;
    for (auto* entry = components; entry; entry = entry->next) {
        if (!entry->type || world->codecs.contains(entry->type)) continue;
        auto [it, added] = factories.try_emplace(entry->type, entry);
        if (!added && it->second && *it->second->make().identity != *entry->make().identity)
            it->second = nullptr;
    }
    for (const auto& [_, factory] : factories)
        if (factory) {
            auto codec = factory->make();
            if (codec.native && codec.create) world->codecs.emplace(codec.type, codec);
        }
    return DesktopHost(std::move(world));
}

detail::DesktopHost::DesktopHost(std::unique_ptr<detail::World> world) :
    world_(std::move(world)), silent_(world_->config.headless || world_->config.graphics.backend == GraphicsBackend::None) {}
detail::DesktopHost::DesktopHost(DesktopHost&&) noexcept = default;
void detail::DesktopHost::relocateRuntime(void* runtime) noexcept {
    if (world_) world_->saveExtension.relocate(runtime);
}
detail::DesktopHost::~DesktopHost() = default;
Jobs& detail::DesktopHost::jobs() noexcept { return world_->jobs; }
Shared detail::DesktopHost::shared() const noexcept { return world_->host.shared(); }
Windows detail::DesktopHost::windows() const noexcept { return world_->host.windows(); }
Status detail::DesktopScene::beginGameScope() {
    if (auto status = world_->access.requireIdle(); !status) return status;
    if (world_->gameScope) return fail("Game scope already open");
    if (auto status = world_->jobs.waitIdle(); !status) return status;
    world_->gameScope = std::make_unique<World::GameScope>();
    world_->gameScope->layers.swap(world_->layers);
    world_->gameScope->cache.swap(world_->resources.cache);
    return {};
}

Status detail::DesktopScene::endGameScope() {
    if (auto status = world_->access.requireIdle(); !status) return status;
    if (!world_->gameScope) return fail("No game scope");
    if (world_->gameScope->context) return fail("Finish the embedded game frame before releasing its scope");
    if (!world_->scene.objects.empty()) return fail("Clear scene before releasing game scope");
    if (auto status = world_->jobs.waitIdle(); !status) return status;
    auto scope = std::move(world_->gameScope);
    scope->layers.swap(world_->layers);
    scope->cache.swap(world_->resources.cache);
    for (auto it : scope->codecs) world_->codecs.erase(it);
    return {};
}

bool detail::DesktopScene::gameViewVisible() const noexcept {
    return !world_->gameScope || !world_->gameScope->hidden;
}

Status detail::DesktopScene::withGameView(bool visible, void* context, bool (*owns)(void*, std::uint64_t), Status (*tick)(void*)) {
    if (auto status = world_->access.requireIdle(); !status) return status;
    if (!world_->gameScope || world_->gameScope->context) return fail("An idle game scope is required");
    auto& scope = *world_->gameScope;
    scope.context = context;
    scope.owns = owns;
    scope.hidden = !visible;
    // The editor already recorded its viewport. Keep it isolated from game
    // modules that submit their own draws, including custom frame callbacks.
    if (scope.hidden) scope.preview.swap(world_->layers);
    world_->windows.muteInput(true);
    struct Restore {
        World& world;
        World::GameScope& scope;
        ~Restore() {
            world.windows.muteInput(false);
            if (scope.hidden) {
                scope.preview.swap(world.layers);
                if (world.layers) world.layers->reset();
            }
            scope.context = nullptr;
            scope.owns = nullptr;
            scope.hidden = false;
        }
    } restore{*world_, scope};
    return tick(context);
}

Status detail::DesktopScene::registerCodec(detail::ComponentCodec codec) {
    if (auto status = world_->access.requireIdle(); !status) return status;
    auto registered = world_->registerCodec(codec);
    if (!registered) return std::unexpected(std::move(registered).error());
    return {};
}
bool detail::DesktopHost::shouldQuit() const noexcept { return world_->quit; }
void detail::DesktopHost::requestQuit() noexcept { world_->quit = true; }
RuntimeProfile* detail::DesktopHost::profile() noexcept { return &world_->profile; }
Result<GraphicsInfo> detail::DesktopHost::graphicsInfo() const {
    return world_->graphics().transform([](const auto& caps) { return caps.graphics; });
}

Result<GameCapabilities> detail::World::graphics() const {
    if (auto status = requireOwner(); !status) return fail(status.error());
    GameCapabilities caps;
    for (const auto& [_, plugin] : modules.entries()) {
        if (!plugin->api->graphicsInfo) continue;
        caps.graphics = plugin->api->graphicsInfo(plugin->state);
        if (caps.graphics.backend == GraphicsBackend::None) continue;
        if (auto* features = plugin->api->service<PresentationFeatures>()) {
            caps.multipleWindows = features->multipleWindows;
            caps.programmableShaders = features->programmableShaders;
            caps.nativeGeometry = features->nativeGeometry;
        }
        break;
    }
    return caps;
}

Result<GameCapabilities> detail::DesktopHost::capabilities() const {
    auto caps = world_->graphics();
    if (!caps) return caps;
    caps->workers = static_cast<unsigned>(world_->jobs.workerCount());
    caps->moduleHotReload = bool(ALPHA_WATCH_MODULES);
    caps->lua = world_->modules.provides<ScriptProvider>(
        [](const auto& provider) { return provider.language == "Lua"; });
    return caps;
}

Status detail::DesktopHost::watchModules() {
    if (!ALPHA_WATCH_MODULES) return fail("Module hot reload unavailable");
    auto bin = executableDirectory(nullptr);
    if (!bin) return fail(bin.error());
    return modules().watchDirectory(*bin / "modules");
}

detail::FrameLayers<RuntimeResources>& detail::DesktopHost::presentation() noexcept {
    if (!world_->layers) world_->layers = std::make_unique<FrameLayers<RuntimeResources>>();
    return *world_->layers;
}

detail::RuntimeAccess& detail::DesktopHost::access() const noexcept { return world_->access; }
Status detail::DesktopHost::checkThread() const { return access().checkThread(); }

Status detail::DesktopHost::shutdown(SceneCleanup cleanup) {
    auto status = world_->shutdown(cleanup);
    if (access().onOwner() && access().stopped() && audio_) retireAudio_(*audio_);
    return status;
}

Status detail::DesktopHost::advanceScripts(float dt, GameInput input) {
    return access().frame([&] {
        world_->acceptingScene = true;
        auto status = detail::withModuleErrors(world_->errors, [&] { return world_->advanceScripts(dt, input); });
        world_->acceptingScene = false;
        return status;
    });
}

Status detail::DesktopHost::tick(float dt, const RenderFrame& frame) {
    return step(dt, &frame, {});
}

Status detail::DesktopHost::step(float dt, const RenderFrame* frame, FrameUpdate update) {
    return access().frame([&] { return present(dt, frame, update); });
}

Status detail::DesktopHost::present(float dt, const RenderFrame* frame, FrameUpdate update) {
    const auto* pending = world_->layers ? &world_->layers->frame : nullptr;
    if (auto status = GameFrame::validateTick(dt, frame, pending, windows()); !status) return status;
    world_->host.frame = frame;
    struct Reset {
        World& world;
        ~Reset() {
            world.host.frame = nullptr;
            if (world.layers) world.layers->reset();
        }
    } reset{*world_};
    using Clock = std::chrono::steady_clock;
    const auto fps = world_->config.headless ? 0u : world_->settings.limit.load(std::memory_order_relaxed);
    const auto start = fps ? Clock::now() : Clock::time_point{};
    auto status = world_->update(dt, update);
    if (fps && status && !shouldQuit())
        std::this_thread::sleep_until(start + std::chrono::duration<double>(1.0 / fps));
    if (!world_->pendingScene.load(std::memory_order_acquire)) return status;
    std::unique_ptr<std::string> scene(world_->pendingScene.exchange(nullptr));
    if (!status) return status;

    return archive().loadResource(*scene);
}

std::uint64_t detail::DesktopHost::assetRevision() const noexcept {
    return world_->resources.revision();
}

Result<std::uint64_t> detail::DesktopScene::revision() const {
    if (auto status = world_->requireOwner(); !status) return fail(status.error());
    return world_->host.sceneRevision;
}

Status detail::DesktopScene::withObjectRollback(void* context, Status (*run)(void*), CreationScope scope) {
    if (auto status = world_->requireOwner(); !status) return status;
    detail::RuntimeAccess::Activation activation(world_->access);
    return world_->creations.run(*this, [&] { return run(context); }, scope);
}

detail::ObjectCreations<std::uint64_t>::Owner detail::DesktopScene::ownObjects(CreationScope::Storage& journal, unsigned offset) {
    return world_->creations.own(journal, offset);
}

Result<GameObject*> detail::DesktopScene::createObject(std::string name, bool persistent) {
    if (auto status = world_->requireOwner(); !status)
        return std::unexpected(std::move(status).error());
    if (persistent && world_->creations.active()) return fail("Cannot persist objects during scene activation");
    auto spawn = [&] { return world_->scene.create(*world_, std::move(name)); };
    return persistent ? spawn() : world_->creations.create(*this, spawn);
}

GameObject* detail::DesktopScene::findObject(std::uint64_t id) const noexcept {
    if (!world_->requireOwner()) return nullptr;
    return world_->creations.hidden(id) ? nullptr : world_->scene.find(id);
}

Status detail::DesktopScene::destroyObject(std::uint64_t id) {
    if (auto status = world_->requireOwner(); !status) return status;
    if (world_->creations.hidden(id)) return fail("Unknown object");
    return world_->scene.destroy(id);
}

}
