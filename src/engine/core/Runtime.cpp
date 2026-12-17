#include "World.hpp"
#include "WorldOperations.hpp"
#include "BuiltinComponents.hpp"
#include <Alpha/Engine/Frame.hpp>
#include <Alpha/Engine/detail/ModuleService.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <new>
#include <utility>

namespace Alpha::Engine {
namespace detail {
namespace {

static_assert(std::atomic_uint64_t::is_always_lock_free);
static_assert(std::atomic<std::string*>::is_always_lock_free);

struct Material024 {
    static constexpr auto type = Material::type;
    std::string source, texture;
    float r, g, b, a, offsetU, offsetV, scaleU, scaleV;
    std::string blend, filter;
};

struct Material028 {
    static constexpr auto type = Material::type;
    std::string source, texture;
    float r, g, b, a, offsetU, offsetV, scaleU, scaleV;
    std::string blend, filter, shader;
    std::vector<std::string> components;
};

struct Material032 {
    static constexpr auto type = Material::type;
    struct Parameter {
        std::string name;
        MaterialParameter::Kind kind;
        std::array<float, 4> numbers;
        std::int32_t integer;
        std::string path;
    };
    std::string source, texture;
    float r, g, b, a, offsetU, offsetV, scaleU, scaleV;
    std::string blend, filter, shader;
    std::vector<std::string> components;
    std::vector<Parameter> parameters;
};

template<class Previous>
Result<void*> upgrade(Result<Previous> old) {
    if (!old) return std::unexpected(std::move(old).error());
    auto* result = new (std::nothrow) Material{
        std::move(old->source), std::move(old->texture), old->r, old->g, old->b, old->a,
        old->offsetU, old->offsetV, old->scaleU, old->scaleV, std::move(old->blend), std::move(old->filter)};
    if (!result) return fail("Cannot upgrade material");
    if constexpr (!std::same_as<Previous, Material024>) {
        result->shader = std::move(old->shader);
        result->components = std::move(old->components);
    }
    if constexpr (std::same_as<Previous, Material032>) {
        for (auto& field : old->parameters)
            result->parameters.push_back({std::move(field.name), field.kind, field.numbers, field.integer,
                                          std::move(field.path)});
    }
    return result;
}

ComponentCodec materialCodec() {
    auto codec = componentCodec<Material>();
    codec.decode = [](std::string_view bytes) -> Result<void*> {
        static const auto oldHeader = binary::header<Material024>();
        if (bytes.starts_with(oldHeader)) return upgrade(deserialize<Material024>(bytes));
        static const auto previousHeader = binary::header<Material028>();
        if (bytes.starts_with(previousHeader)) return upgrade(deserialize<Material028>(bytes));
        static const auto header032 = binary::header<Material032>();
        if (bytes.starts_with(header032)) return upgrade(deserialize<Material032>(bytes));
        return componentCodec<Material>().decode(bytes);
    };
#if ALPHA_DOCUMENT_FORMATS
    codec.fromDocument = [](const Value& node) -> Result<void*> {
        if (!node.find("shader") && !node.find("components")) return upgrade(fromValue<Material024>(node));
        if (!node.find("parameters")) return upgrade(fromValue<Material028>(node));
        if (!node.find("variants") && !node.find("state")) return upgrade(fromValue<Material032>(node));
        return componentCodec<Material>().fromDocument(node);
    };
#endif
    return codec;
}

template<class T> void addBuiltin(Codecs& codecs) {
    if constexpr (std::same_as<T, Material>)
        codecs.emplace(T::type, materialCodec());
    else
        codecs.emplace(T::type, componentCodec<T>());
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
               if (std::this_thread::get_id() == world.owner && world.layingOut)
                   world.overlay.insert(world.overlay.end(), quads.begin(), quads.end());
           },
           [](void* context) noexcept -> std::span<const OverlayQuad> {
               auto& world = *static_cast<World*>(context);
               if (std::this_thread::get_id() != world.owner || world.layingOut) return {};
               return world.overlay;
           }, 0,
           [](void* context, const char* path) noexcept {
               return path && static_cast<World*>(context)->settings.resourceEnabled(path);
           }}, scene(host.objectGroupCount) {
    host.services = services.reader();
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

World::~World() {
    if (auto status = shutdown(); !status) log(this, status.error().c_str());
}

Status World::shutdown() {
    if (stopped) return {};
    if (ticking || reloader.busy_) return fail("Cannot shut down during a tick or module operation");
    stopped = true;
    quit = true;
    resources.cache.close();
    auto status = jobs.waitIdle();
    scene.objects.clear();
    resources.publish({});
#if ALPHA_DOCUMENT_FORMATS
    settings.disconnect();
#endif
    windows.disconnect();
    modules.clear();
    reloader.rebuild();
    return status;
}

Status World::requireOwner() const {
    if (owner != std::this_thread::get_id())
        return fail("Scene and module edits must run on the owning thread");
    if (stopped) return fail("Runtime is shut down");
    if (reloader.busy_) return fail("Module operation in progress");
    return {};
}

Result<const Codecs::value_type*> World::registerCodec(ComponentCodec codec) {
    if (auto status = requireOwner(); !status)
        return std::unexpected(std::move(status).error());
    if (!codec.type || !*codec.type) return fail("Empty component type");
    const auto it = codecs.find(std::string_view(codec.type));
    if (it == codecs.end()) return &*codecs.emplace(codec.type, codec).first;
    const auto& known = it->second;
    if (*known.identity != *codec.identity ||
        known.size != codec.size || known.alignment != codec.alignment)
        return fail(std::string("Conflicting component type: ") + codec.type);
    return &*it;
}

Status World::update(float dt, FrameUpdate update) {
    if (!std::isfinite(dt) || dt < 0) return fail("Invalid delta time");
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

Status World::runFrame(float dt, FrameUpdate update) {
    if (auto status = scheduler.runPhase(jobs, Phase::BeforeUpdate, dt); !status) return status;
    auto simulate = [&](auto& object, auto& view) {
        object.simulating = true;
        for (auto& b : object.behaviours) {
            if (!b->instance) continue;
            const auto revision = object.compositionRevision;
            b->instance->tick(view, object.active && b->enabled, dt);
            if (revision != object.compositionRevision) view = object.view();
        }
        const auto revision = object.compositionRevision;
        if (object.scripted || object.retiring) object.componentEvents(dt);
        if (object.compositionRevision != revision) view = object.view();
        object.simulating = false;
    };
    if (update.after) {
        if (update.simulate) {
            auto status = scene.parallelObjects(jobs, modules, [&](std::size_t i) -> Status {
                auto& object = *scene.objects[i]->state_;
                auto view = object.view();
                simulate(object, view);
                return {};
            });
            if (!status) return status;
        }
        if (auto status = update.after(update.context); !status) return status;
    }
    if (layers) {
        if (auto status = prepareLayers(); !status) return status;
    }
    const auto& processors = scheduler.processors();
    auto updated = scene.parallelObjects(jobs, modules, [&](std::size_t i) -> Status {
        auto& object = *scene.objects[i]->state_;
        auto view = object.view();
        if (update.simulate && !update.after) simulate(object, view);
        for (auto* p : processors)
            if (object.active || p->api->phase == Phase::Layout) p->api->process(p->state, &view, dt);
        return {};
    });
    if (!updated) return updated;
    if (auto status = scheduler.runPhase(jobs, Phase::AfterUpdate, dt); !status) return status;
    layingOut = true;
    auto status = scheduler.runPhase(jobs, Phase::Layout, dt);
    layingOut = false;
    if (status) {
        auto* extra = host.frame;
        RenderFrame frame{};
        if (layers) {
            frame = layers->frame.frame(extra ? extra->window : 0);
            host.frame = &frame;
        }
        status = scheduler.runPhase(jobs, Phase::MainThread, dt);
        host.frame = extra;
    }
    overlay.clear();
    return status;
}

Status World::prepareLayers() {
    if (auto status = layers->refresh(RuntimeResources(*this)); !status) return status;
    if (auto status = layers->appendOverlay(); !status) return status;
    auto* extra = host.frame;
    auto target = extra && extra->window ? host.windows().get(extra->window) : host.windows().main();
    const auto width = target ? target->width().value_or(host.width) : host.width;
    const auto height = target ? target->height().value_or(host.height) : host.height;
    if (auto status = layers->paint(width, height, desktopInput(host.windows(), 0)); !status) return status;
    return extra ? layers->frame.append(*extra) : Status{};
}

}

Result<detail::DesktopHost> detail::DesktopHost::create(Config config, const char* executable,
                                                        const detail::ComponentFactory* components) {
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
detail::DesktopHost::~DesktopHost() = default;
Jobs& detail::DesktopHost::jobs() noexcept { return world_->jobs; }
Shared detail::DesktopHost::shared() const noexcept { return world_->host.shared(); }
Windows detail::DesktopHost::windows() const noexcept { return world_->host.windows(); }
Status detail::DesktopScene::registerCodec(detail::ComponentCodec codec) {
    auto registered = world_->registerCodec(codec);
    if (!registered) return std::unexpected(std::move(registered).error());
    return {};
}
bool detail::DesktopHost::shouldQuit() const noexcept { return world_->quit; }
void detail::DesktopHost::requestQuit() noexcept { world_->quit = true; }
Result<GraphicsInfo> detail::DesktopHost::graphicsInfo() const {
    if (auto status = world_->requireOwner(); !status)
        return std::unexpected(std::move(status).error());
    for (const auto& [_, plugin] : world_->modules.entries()) {
        if (plugin->api->graphicsInfo) {
            auto info = plugin->api->graphicsInfo(plugin->state);
            return info;
        }
    }
    return {};
}

Result<GameCapabilities> detail::DesktopHost::capabilities() const {
    auto graphics = graphicsInfo();
    if (!graphics) return fail(graphics.error());
    const bool video = graphics->backend != GraphicsBackend::None;
    return GameCapabilities{*graphics, static_cast<unsigned>(world_->jobs.workerCount()), video, video,
                            bool(ALPHA_WATCH_MODULES), world_->modules.provides<ScriptProvider>(
                                [](const auto& provider) { return provider.language == "Lua"; })};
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

Status detail::DesktopHost::shutdown() {
    if (world_->owner != std::this_thread::get_id()) return fail("Shut down on the owning thread");
    return world_->shutdown();
}

Status detail::DesktopHost::tick(float dt, const RenderFrame& frame) {
    return step(dt, &frame, {});
}

Status detail::DesktopHost::step(float dt, const RenderFrame* frame, FrameUpdate update) {
    if (auto status = world_->requireOwner(); !status) return status;
    if (world_->ticking) return fail("Nested runtime tick");
    if (frame) {
        if (world_->layers && world_->layers->frame.aliases(*frame))
            return fail("Cannot submit the current draw buffer twice");
        if (frame->objectCount && !frame->objects) return fail("Missing render objects");
        for (unsigned i = 0; i < frame->objectCount; ++i)
            if (!frame->objects[i].transform) return fail("Missing render transform");
        if (frame->window && !windows().get(frame->window)) return fail("Unknown window ID");
    }
    world_->ticking = true;
    world_->host.frame = frame;
    struct Reset {
        World& world;
        ~Reset() {
            world.host.frame = nullptr;
            world.ticking = false;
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

    auto ext = scene->substr(scene->find_last_of('.') + 1);
    for (char& c : ext) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    struct Request {
        detail::SceneArchive archive;
        std::string_view format;
        Status result;
    } request{archive(), ext, fail("Missing scene data")};
    auto receive = [](void* context, const char* data, std::size_t length, std::uint64_t) noexcept {
        auto& request = *static_cast<Request*>(context);
        if (!data || !length) return;
        std::string_view bytes(data, length);
        if (request.format == "asav") {
            auto payload = detail::savePayload(bytes);
            if (!payload) {
                request.result = std::unexpected(std::move(payload).error());
                return;
            }
            bytes = *payload;
        }
        request.result = request.archive.deserializeGame(bytes, request.format);
    };
    if (!detail::readResource(world_.get(), scene->c_str(), receive, &request))
        return fail("Cannot read scene: " + *scene);
    if (!request.result) return fail("Cannot load scene " + *scene + ": " + request.result.error());
    return {};
}

Result<GameObject*> detail::DesktopScene::createObject(std::string name) {
    if (auto status = world_->requireOwner(); !status)
        return std::unexpected(std::move(status).error());
    return world_->scene.create(*world_, std::move(name));
}

GameObject* detail::DesktopScene::findObject(std::uint64_t id) const noexcept {
    return world_->scene.find(id);
}

Status detail::DesktopScene::destroyObject(std::uint64_t id) {
    if (auto status = world_->requireOwner(); !status) return status;
    return world_->scene.destroy(id);
}

}
