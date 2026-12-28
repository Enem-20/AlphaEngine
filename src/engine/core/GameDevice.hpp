#pragma once

#include <Alpha/Engine/Frame.hpp>
#include <Alpha/Engine/GameInput.hpp>
#include <Alpha/Contracts/Graphics.hpp>
#include <Alpha/Engine/GameAudio.hpp>
#include <Alpha/Engine/GameJobs.hpp>
#include <Alpha/Engine/GameWindows.hpp>
#include <Alpha/Engine/Settings.hpp>
#include <Alpha/Engine/Shared.hpp>
#include <Alpha/Engine/detail/RuntimeAccess.hpp>
#if ALPHA_PS1
#include <Alpha/Engine/detail/StaticModules.hpp>
#else
#include <Alpha/Engine/detail/ModuleService.hpp>
#endif
#if __has_include(<string>)
#include <Alpha/Engine/GameSettings.hpp>
#endif

namespace Alpha::Engine {

namespace detail { struct GameSession; }
#if !ALPHA_PS1
struct RuntimeProfile;
#endif

struct GameConfig {
    GraphicsOptions graphics{};
    unsigned width = 320, height = 240;
    const char* title = "AlphaEngine";
    unsigned workers{}, maxFps = 60;
    bool silent{};
    unsigned frameLimit{};
    PresentMode presentMode = PresentMode::Fifo;
    unsigned msaaSamples = 1;
    bool fullscreen{};
    const char* windowTitle{};
    bool headless{};
    bool adaptive = true;
    const char* settingsFile{};
    // Called when an already committed scene change encounters a teardown error.
    void (*onCleanupError)(const Status&) noexcept{};
#if __has_include(<filesystem>)
    std::string preferences;
#endif
#if !ALPHA_PS1
    HotReloadSettings hotReload;
#endif
#if __has_include(<string>)
    [[nodiscard]] Status applySettings(const GamePreferences& settings);
#endif
};

class GameDevice {
    friend class GameWindows;
    friend struct detail::GameSession;
    [[nodiscard]] Status present(float dt, const RenderFrame& frame);
    [[nodiscard]] Status shutdown(detail::SceneCleanup cleanup);
#if ALPHA_PS1
    detail::RuntimeAccess access_;
    detail::RuntimeAccess& access() noexcept { return access_; }
    friend class GameWindow;
    Camera2D camera_{};
#else
    detail::RuntimeAccess& access() noexcept;
#endif
    GameJobs jobs_;
#if ALPHA_PS1
    GraphicsInfo info_{};
    GameInput pads_[2]{};
    bool quit_{};
    unsigned limit_{};
    detail::ConsoleSettings preferences_;
    detail::SharedOwner messages_;
#else
    struct Desktop;
    Desktop* runtime_{};
    Windows windowService_{nullptr};
    unsigned remaining_{};
#endif
    GameAudio audio_;
public:
    GameDevice() = default;
    GameDevice(const GameDevice&) = delete;
    GameDevice& operator=(const GameDevice&) = delete;
    ~GameDevice();
    [[nodiscard]] Status checkThread() const;
    [[nodiscard]] Status drainJobs();
    [[nodiscard]] Status shutdown() { return shutdown({}); }
    template<class Draw>
    [[nodiscard]] Status drawScene([[maybe_unused]] auto& frame, [[maybe_unused]] unsigned width,
                                   [[maybe_unused]] unsigned height, Draw&& draw) const {
#if ALPHA_PS1
        if (camera_ == Camera2D{}) frame.clip(width, height);
        auto result = draw();
        frame.clip(0, 0);
        return result;
#else
        return draw();
#endif
    }
    [[nodiscard]] Status open(const GameConfig& config = {}, const char* executable = nullptr);
    [[nodiscard]] Status tick(float dt, const RenderFrame& frame);
    [[nodiscard]] Result<GraphicsInfo> graphicsInfo() const;
#if !ALPHA_PS1
    RuntimeProfile* profile() noexcept;
#endif
    [[nodiscard]] Result<GameCapabilities> capabilities() const;
#if ALPHA_PS1
    [[nodiscard]] detail::StaticModules modules() const {
        auto features = capabilities();
        return features ? detail::StaticModules(features->lua) : detail::StaticModules{};
    }
#else
    [[nodiscard]] detail::ModuleService modules() const noexcept;
#endif
    [[nodiscard]] Status watchModules();
    [[nodiscard]] GameInput input(unsigned port = 0) const;
    bool shouldQuit() const;
    void requestQuit();
    GameAudio& audio() { return audio_; }
    Settings settings() const noexcept;
    Shared shared() const noexcept;
#if __has_include(<string>)
    [[nodiscard]] Result<GamePreferences> currentSettings() const;
    [[nodiscard]] Status applySettings(GamePreferences settings);
#endif
    [[nodiscard]] Status saveSettings() const;
    [[nodiscard]] Status reloadSettings();
    GameJobs& jobs() noexcept { return jobs_; }
    GameWindows windows() noexcept { return GameWindows(*this); }
};

[[nodiscard]] GameConfig gameConfig();
int runGame(GameDevice& device);
}
