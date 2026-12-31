#pragma once

#if ALPHA_PACKED_GAME
#include <Alpha/Engine/GameMaterials.hpp>
#include <Alpha/Engine/GameScripts.hpp>
#if __has_include(<filesystem>)
#include <filesystem>
#endif
#include <Alpha/Engine/GameLua.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/Script.hpp>
#include <Alpha/Engine/Material.hpp>
#include <Alpha/Engine/Drawable.hpp>

namespace Alpha::Engine {

using GameScriptContext = ScriptContext;
template<class T> concept GameScript = Script<T>;

namespace Game {
#if ALPHA_GAME_WATCH_MODULES
inline constexpr bool canWatchModules = true;
#else
inline constexpr bool canWatchModules = false;
#endif
inline constexpr bool hasLua = GameLua::available();
inline constexpr bool hasUI = true;
inline constexpr bool hasRenderer = true;

[[nodiscard]] inline Result<Config> configuration(const char* = nullptr) { return gameConfig(); }

#if __has_include(<filesystem>)
[[nodiscard]] inline Result<Config> configuration(const char* executable, const std::filesystem::path& preferences) {
    auto config = configuration(executable);
    if (config && !preferences.empty()) config->preferences = preferences.generic_string();
    return config;
}
#endif

[[nodiscard]] inline Result<Runtime> create(const char* executable, const Config& config) {
    return Runtime::create(config, executable);
}

[[nodiscard]] inline Result<Runtime> create(const char* executable = nullptr) {
    return create(executable, gameConfig());
}
}

int runGame(Runtime& runtime);
}
#elif __has_include(<Alpha/Engine/detail/DesktopGame.hpp>)
#include <Alpha/Engine/detail/DesktopGame.hpp>
#else
// Library consumers own main() and can use scene systems without a generated game entry.
#include <Alpha/Engine/Runtime.hpp>
#endif
