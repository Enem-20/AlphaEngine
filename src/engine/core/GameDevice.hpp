#pragma once

#include <Alpha/Engine/Frame.hpp>
#include <Alpha/Engine/GameInput.hpp>
#include <Alpha/Contracts/Graphics.hpp>
#include <Alpha/Engine/GameAudio.hpp>
#include <Alpha/Engine/GameJobs.hpp>
#include <Alpha/Engine/GameWindows.hpp>
#include <Alpha/Engine/Settings.hpp>
#include <Alpha/Engine/Shared.hpp>
#if ALPHA_PS1
#include <Alpha/Engine/detail/StaticModules.hpp>
#else
#include <Alpha/Engine/detail/ModuleService.hpp>
#endif
#if __has_include(<string>)
#include <Alpha/Engine/GameSettings.hpp>
#endif

namespace Alpha::Engine {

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

namespace detail { struct GameSession; }

class GameDevice {
    friend class GameWindows;
#if ALPHA_PS1
    friend class GameWindow;
    friend struct detail::GameSession;
    Camera2D camera_{};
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
    [[nodiscard]] Status open(const GameConfig& config = {}, const char* executable = nullptr);
    [[nodiscard]] Status tick(float dt, const RenderFrame& frame);
    [[nodiscard]] Result<GraphicsInfo> graphicsInfo() const;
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
