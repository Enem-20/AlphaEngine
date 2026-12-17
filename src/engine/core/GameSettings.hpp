#pragma once

#include <Alpha/Contracts/Graphics.hpp>
#if !ALPHA_PS1
#include <Alpha/Engine/HotReload.hpp>
#if !ALPHA_PACKED_GAME
#include <Alpha/Engine/SaveFile.hpp>
#endif
#endif

namespace Alpha::Engine {

struct VideoSettings {
    static constexpr auto settingsKey = "graphics";
    std::string backend = "auto";
    bool vsync = true;
    std::string presentMode = "auto";
    std::uint32_t maxFps{};
    bool fullscreen{};
    std::uint32_t width = 1280, height = 720;
    std::uint32_t msaaSamples = 1;

    PresentMode mode() const noexcept {
        if (presentMode == "mailbox") return PresentMode::Mailbox;
        if (presentMode == "immediate") return PresentMode::Immediate;
        if (presentMode == "fifo") return PresentMode::Fifo;
        return vsync ? PresentMode::Fifo : PresentMode::Immediate;
    }
};

struct PerformanceSettings {
    static constexpr auto settingsKey = "performance";
    std::size_t workers{};
    bool adaptive = true;
};

struct GamePreferences {
    VideoSettings graphics;
    PerformanceSettings performance;
#if !ALPHA_PS1
    HotReloadSettings hotReload;
#endif
};

#if ALPHA_PACKED_GAME || ALPHA_PS1
using GameSettings = GamePreferences;
#else
struct GameSettings {
    VideoSettings graphics;
    PerformanceSettings performance;
#if ALPHA_DOCUMENT_FORMATS
    Json::Object game;

    template<class T> [[nodiscard]] Status set(std::string key, const T& value) {
        auto encoded = toValue(value);
        if (!encoded) return std::unexpected(std::move(encoded).error());
        game.insert_or_assign(std::move(key), std::move(*encoded));
        return {};
    }
    template<class T> [[nodiscard]] Result<T> get(std::string_view key) const {
        auto it = game.find(key);
        if (it == game.end()) return fail("Missing game setting: " + std::string(key));
        return fromValue<T>(it->second);
    }
#endif
    HotReloadSettings hotReload;
};

[[nodiscard]] ALPHA_API Result<GameSettings> loadSettings(const std::filesystem::path& path);
[[nodiscard]] ALPHA_API Status saveSettings(const std::filesystem::path& path, const GameSettings& settings);
#endif

}
