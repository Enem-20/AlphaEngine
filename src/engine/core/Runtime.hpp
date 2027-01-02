#pragma once

#include <Alpha/Engine/detail/RuntimeServices.hpp>
#include <Alpha/Engine/SaveExtension.hpp>
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <Alpha/Engine/FrameProfiler.hpp>
#include <type_traits>
#endif

namespace Alpha::Engine {

namespace api {

template<class Services>
class Runtime final {
    using Name = detail::RuntimeName;
    using Path = detail::RuntimePath;
    using Id = typename Services::ObjectId;
    using Configuration = typename Services::Configuration;
    using SettingsData = typename Services::SettingsData;

    Services services_;
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
    friend class Alpha::Engine::FrameProfiler;
    FrameProfiler* profiler_{};
#endif
    explicit Runtime(Services&& services) noexcept : services_(static_cast<Services&&>(services)) {}

public:
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
    // Per running game, independent of whether the profiler is recording.
    Net::Simulation networkSimulation{};
#endif
    Runtime(Runtime&& other) noexcept : services_(static_cast<Services&&>(other.services_))
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
        , profiler_(other.profiler_), networkSimulation(other.networkSimulation)
#endif
    {
        if constexpr (requires { services_.relocateRuntime(this); }) services_.relocateRuntime(this);
    }
    ~Runtime() = default;
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    [[nodiscard]] static Result<Runtime> create(Configuration config = {}) {
        return create(static_cast<Configuration&&>(config), nullptr);
    }
    [[nodiscard]] static Result<Runtime> create(Configuration config, const char* executable) {
        auto services = Services::create(static_cast<Configuration&&>(config), executable);
        if (!services) return fail(services.error());
        return Runtime(static_cast<Services&&>(*services));
    }

    auto& jobs() noexcept { return services_.device().jobs(); }
    [[nodiscard]] Shared shared() const noexcept { return services_.device().shared(); }
    [[nodiscard]] auto windows() const noexcept { return services_.device().windows(); }
    [[nodiscard]] Settings settings() const noexcept { return services_.device().settings(); }
    [[nodiscard]] auto currentSettings() const { return services_.device().currentSettings(); }
    [[nodiscard]] Status applySettings(SettingsData settings) {
        return services_.device().applySettings(static_cast<SettingsData&&>(settings));
    }
    [[nodiscard]] Status saveSettings() const { return services_.device().saveSettings(); }
    [[nodiscard]] Status reloadSettings() { return services_.device().reloadSettings(); }

    [[nodiscard]] auto resources() const { return services_.resources(); }
    [[nodiscard]] auto assetRevision() const { return services_.assetRevision(); }
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
    [[nodiscard]] auto spriteShaderRevision() const { return services_.device().modules().shaderRevision(); }
    [[nodiscard]] Status validateSpriteShader(const Material& material) const {
        return services_.device().modules().validateSpriteShader(material);
    }
#endif
    [[nodiscard]] auto loadResource(Name path) { return resources().loadResource(static_cast<Name&&>(path)); }
    [[nodiscard]] Status invalidateResource(const Name& path) { return resources().invalidateResource(path); }

    [[nodiscard]] auto sceneRevision() const { return services_.scene().revision(); }
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE && !ALPHA_PACKED_GAME
    // Call between ticks. Live instances run their first updated frame here.
    // New instances read the accepted source until the session is cleared.
    [[nodiscard]] Result<unsigned> reloadLuaBehaviour(std::string_view path, std::string_view source, float dt) {
        return services_.scene().reloadBehaviour("Lua", path, source, dt);
    }
    // At Play start, pin the first successful load so asset sync cannot
    // replace a running script behind the editor's live reload switch.
    [[nodiscard]] Status clearLuaBehaviourSources(bool pin = false) {
        return services_.scene().clearBehaviourSources("Lua", pin);
    }
    // Scope input and presentation to one embedded game tick. The host keeps
    // processing window events even when the editor owns the viewport.
    // A headless host can pass nullptr when it has no visible objects.
    [[nodiscard]] Status withGameView(bool visible, bool focused, auto&& hostObject, auto&& tick) {
        if (visible && focused) return tick();
        struct View {
            decltype((hostObject)) owns;
            decltype((tick)) frame;
        } view{hostObject, tick};
        bool (*owns)(void*, std::uint64_t) = nullptr;
        if constexpr (!std::is_null_pointer_v<std::remove_cvref_t<decltype(hostObject)>>)
            owns = [](void* p, std::uint64_t id) { return bool(static_cast<View*>(p)->owns(id)); };
        return services_.scene().withGameView(visible, &view, owns,
            [](void* p) -> Status { return static_cast<View*>(p)->frame(); });
    }
    [[nodiscard]] bool gameViewVisible() const noexcept { return services_.scene().gameViewVisible(); }
#endif
    using CreationScope = typename detail::RuntimeTransaction<Services>::Scope;
    template<class F> requires detail::SceneTransactions<Services>
    [[nodiscard]] Status withObjectRollback(F action, CreationScope scope = {}) {
        return services_.scene().withObjectRollback(&action, [](void* data) { return (*static_cast<F*>(data))(); }, scope);
    }
    [[nodiscard]] auto createObject(Name name) { return services_.scene().createObject(static_cast<Name&&>(name)); }
    [[nodiscard]] auto createPersistentObject(Name name) {
        return services_.scene().createObject(static_cast<Name&&>(name), true);
    }
    [[nodiscard]] auto ownObjects(auto& journal, unsigned offset) { return services_.scene().ownObjects(journal, offset); }
    auto* findObject(Id id) noexcept { return services_.scene().findObject(id); }
    [[nodiscard]] Status destroyObject(Id id) { return services_.scene().destroyObject(id); }

    [[nodiscard]] Status beginGameScope() requires requires { services_.scene().beginGameScope(); } {
        return services_.scene().beginGameScope();
    }
    [[nodiscard]] Status endGameScope() requires requires { services_.scene().endGameScope(); } {
        return services_.scene().endGameScope();
    }
    template<class... T> [[nodiscard]] Status registerComponents() {
        return services_.scene().template registerComponents<T...>();
    }
    [[nodiscard]] auto membershipRevision() const { return services_.scene().membershipRevision(); }
    template<class T> bool mayHaveComponent() const noexcept {
        if constexpr (requires { services_.scene().template mayHaveComponent<T>(); })
            return services_.scene().template mayHaveComponent<T>();
        else return true;
    }
    template<class... T, class F> void each(F&& visit) {
        services_.scene().template each<T...>(static_cast<F&&>(visit));
    }

    [[nodiscard]] Status attachSaveExtension(SaveExtension& extension) {
        return services_.archive().attachSaveExtension(extension);
    }
    [[nodiscard]] auto serializeGame(detail::SharedKey format = {}) const {
        return services_.archive().serializeGame(format);
    }
    [[nodiscard]] Status deserializeGame(detail::SharedKey bytes, detail::SharedKey format = {}) {
        return services_.archive().deserializeGame(bytes, format);
    }
    [[nodiscard]] Status saveGame(const Path& path) const { return services_.archive().saveGame(path); }
    [[nodiscard]] auto saveGameAsync(Path path) {
        return services_.archive().saveGameAsync(static_cast<Path&&>(path));
    }
    [[nodiscard]] Status loadGame(const Path& path) { return services_.archive().loadGame(path); }

    template<class T> [[nodiscard]] Status saveGame(const Path& path, const T& progress) const {
        return services_.archive().saveGame(path, progress);
    }
    template<class T> [[nodiscard]] auto saveGameAsync(Path path, const T& progress) {
        return services_.archive().saveGameAsync(static_cast<Path&&>(path), progress);
    }
    template<class T> [[nodiscard]] Status loadGame(const Path& path, T& progress) {
        return services_.archive().loadGame(path, progress);
    }

    [[nodiscard]] Status loadModule(const Path& path) {
        if constexpr (detail::LoadsModules<Services>)
            return services_.device().modules().loadModule(path);
        else return fail("Dynamic modules disabled in this build");
    }
    [[nodiscard]] Status loadBuiltin(ModuleEntry entry, ModuleApiEntry api = nullptr) {
        if constexpr (detail::LoadsBuiltins<Services>)
            return services_.device().modules().loadBuiltin(entry, api);
        else return fail("Modules are selected at link time");
    }
    [[nodiscard]] Result<bool> hasModule(detail::SharedKey name) const requires detail::ModuleCatalog<Services> {
        return services_.device().modules().hasModule(name);
    }
    [[nodiscard]] Status unloadModule(detail::SharedKey name) {
        if constexpr (detail::UnloadsModules<Services>)
            return services_.device().modules().unloadModule(name);
        else return fail("Cannot unload a statically linked module");
    }
    [[nodiscard]] Status enableLuaHints(const Path& path) {
        if constexpr (requires { services_.device().modules().enableLuaHints(path); })
            return services_.device().modules().enableLuaHints(path);
        else return fail("Generate Lua hints on the development host");
    }
    [[nodiscard]] Status watchDirectory(const Path& path) {
        if constexpr (requires { services_.device().modules().watchDirectory(path); })
            return services_.device().modules().watchDirectory(path);
        else return fail("Module watching disabled in this build");
    }
    [[nodiscard]] Status watchModules() {
        if constexpr (requires { services_.device().watchModules(); })
            return services_.device().watchModules();
        else return fail("Module watching disabled in this build");
    }

    [[nodiscard]] auto capabilities() const { return services_.device().capabilities(); }
    [[nodiscard]] Result<GraphicsInfo> graphicsInfo() const { return services_.device().graphicsInfo(); }
    [[nodiscard]] auto input(unsigned port = 0) const { return services_.device().input(port); }
    auto& audio() noexcept { return services_.device().audio(); }
    auto& ui() noexcept { return services_.presentation().ui(); }
    auto& draw() noexcept { return services_.presentation().frame; }
    auto& overlay() noexcept { return services_.presentation().overlay(); }
    auto& meshes() noexcept { return services_.presentation().meshes(); }
    template<class T> [[nodiscard]] Result<const T*> useAtlas(const char* path) {
        return services_.presentation().template useAtlas<T>(path, resources());
    }

    // Advance object behaviours without polling devices, updating UI or presenting.
    [[nodiscard]] Status advanceScripts(float dt, GameInput input) {
        if (!(dt > 0 && dt <= 1)) return fail("Invalid simulation step");
        return services_.advanceScripts(dt, input);
    }
    [[nodiscard]] Status tick(float deltaSeconds) {
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
        auto zone = FrameProfiler::zone(*this, "Runtime", "Tick");
#endif
        return services_.tick(deltaSeconds);
    }
    [[nodiscard]] Status tick(float deltaSeconds, const RenderFrame& frame) {
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
        auto zone = FrameProfiler::zone(*this, "Runtime", "Submit frame");
#endif
        return services_.tick(deltaSeconds, frame);
    }
    template<class F> [[nodiscard]] Status tick(float dt, bool simulate, F&& afterUpdate) {
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
        auto zone = FrameProfiler::zone(*this, "Runtime", simulate ? "Tick and present" : "Present");
#endif
        return services_.tick(dt, simulate, static_cast<F&&>(afterUpdate));
    }
    [[nodiscard]] Status tick(float dt, bool simulate) { return tick(dt, simulate, [] {}); }
    bool shouldQuit() const noexcept { return services_.shouldQuit(); }
    void requestQuit() noexcept { services_.device().requestQuit(); }
    [[nodiscard]] Status shutdown() { return services_.shutdown(); }
};

}

using Runtime = api::Runtime<detail::RuntimeServices>;
#if ALPHA_MEGADRIVE
namespace MegaDrive {
template<unsigned Capacity, class... Components>
using CartridgeRuntime = api::Runtime<detail::CartridgeHost<Capacity, Components...>>;
}
#endif

}
