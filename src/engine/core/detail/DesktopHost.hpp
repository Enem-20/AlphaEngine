#pragma once

#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/GameSettings.hpp>
#include <Alpha/Engine/Jobs.hpp>
#include <Alpha/Engine/RuntimeResources.hpp>
#include <Alpha/Engine/detail/ModuleService.hpp>
#include <Alpha/Engine/detail/RuntimeAccess.hpp>
#include <Alpha/Engine/detail/SceneArchive.hpp>
#include <Alpha/Engine/detail/DesktopScene.hpp>
#include <Alpha/Engine/detail/FrameLayers.hpp>
#include <Alpha/Engine/detail/ScriptReflection.hpp>
#include <Alpha/Engine/GameAudio.hpp>
#include <ResourceMemory.hpp>

namespace Alpha::Engine {

class GameDevice;
struct RuntimeProfile;

struct Config {
    std::size_t workers = 0;
    bool adaptive = true;
    std::filesystem::path assetRoot = "assets";
    std::string windowTitle = "AlphaEngine";
    std::uint32_t width = 1280, height = 720;
    bool headless = false;
    GraphicsOptions graphics{};
    void (*onLog)(std::string_view) noexcept = nullptr;
    PresentMode presentMode = PresentMode::Fifo;
    bool fullscreen{};
    std::uint32_t maxFps{};
    std::filesystem::path settingsFile;
#ifdef ALPHA_DISABLE_SETTINGS_WATCH_DEFAULT
    bool watchSettings = false;
#else
    bool watchSettings = true;
#endif
    std::uint32_t msaaSamples = 1;
#if ALPHA_DOCUMENT_FORMATS
    Json::Object game;
#endif
    ResourceMemory resourceMemory;
    HotReloadSettings hotReload;
    [[nodiscard]] ALPHA_API Status applySettings(const GameSettings& settings);
};

namespace detail {
[[nodiscard]] ALPHA_API Result<std::filesystem::path> executableDirectory(const char* argv0);

struct FrameUpdate {
    bool simulate = true;
    void* context{};
    Status (*after)(void*){};
};

class ALPHA_API DesktopHost final {
    friend class Alpha::Engine::GameDevice;
    std::unique_ptr<World> world_;
    std::shared_ptr<GameAudio> audio_;
    void (*retireAudio_)(GameAudio&){};
    bool silent_;
    explicit DesktopHost(std::unique_ptr<World>);
    RuntimeAccess& access() const noexcept;
    [[nodiscard]] Status step(float dt, const RenderFrame* frame, FrameUpdate update);
    [[nodiscard]] Status present(float dt, const RenderFrame* frame, FrameUpdate update);

public:
    using Configuration = Config;
    using ObjectId = std::uint64_t;
    using SettingsData = GameSettings;
    [[nodiscard]] static Result<DesktopHost> create(Config config, const char* executable = nullptr,
        const ComponentFactory* components = ComponentFactory::catalog());
    DesktopHost(DesktopHost&&) noexcept;
    void relocateRuntime(void*) noexcept;
    ~DesktopHost();

    DesktopHost& device() noexcept { return *this; }
    const DesktopHost& device() const noexcept { return *this; }
    DesktopScene scene() const noexcept { return DesktopScene(*world_); }
    SceneArchive archive() const noexcept { return SceneArchive(*world_); }
    ModuleService modules() const noexcept { return ModuleService(*world_); }
    RuntimeResources resources() const { return RuntimeResources(*world_); }
    [[nodiscard]] std::uint64_t assetRevision() const noexcept;

    Jobs& jobs() noexcept;
    [[nodiscard]] Shared shared() const noexcept;
    [[nodiscard]] Windows windows() const noexcept;
    [[nodiscard]] Settings settings() const noexcept;
    [[nodiscard]] Result<GameSettings> currentSettings() const;
    [[nodiscard]] Status applySettings(GameSettings settings);
    [[nodiscard]] Status saveSettings() const;
    [[nodiscard]] Status reloadSettings();
    [[nodiscard]] Result<GraphicsInfo> graphicsInfo() const;
    RuntimeProfile* profile() noexcept;
    [[nodiscard]] Result<GameCapabilities> capabilities() const;
    [[nodiscard]] Status watchModules();
    [[nodiscard]] GameInput input(unsigned port = 0) const noexcept { return desktopInput(windows(), port); }
    template<class = void> GameAudio& audio() noexcept {
        // AlphaDevice is an optional link dependency. Bind its cleanup only on first use.
        if (!audio_) {
            auto& device = desktopAudio(audio_, silent_);
            retireAudio_ = [](GameAudio& value) { value.retire(); };
            if (access().stopped()) retireAudio_(device);
        }
        return *audio_;
    }
    FrameLayers<RuntimeResources>& presentation() noexcept;

    [[nodiscard]] Status advanceScripts(float dt, GameInput);
    [[nodiscard]] Status tick(float dt) { return step(dt, nullptr, {}); }
    template<class F> [[nodiscard]] Status tick(float dt, bool simulate, F&& afterUpdate) {
        auto call = [&] { return invokeChecked(afterUpdate); };
        return step(dt, nullptr, {simulate, &call, [](void* ctx) { return (*static_cast<decltype(call)*>(ctx))(); }});
    }
    [[nodiscard]] Status shutdown(SceneCleanup cleanup = {});
    [[nodiscard]] Status checkThread() const;
    [[nodiscard]] Status tick(float dt, const RenderFrame& frame);
    bool shouldQuit() const noexcept;
    void requestQuit() noexcept;
};

}
}
