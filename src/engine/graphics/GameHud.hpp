#pragma once

#include <Alpha/Engine/Game.hpp>
#if ALPHA_SCREEN || (defined(ALPHA_SCREEN_PATH) && __has_include(<Alpha/Engine/LuaUI.hpp>))
#include <Alpha/Engine/LuaUI.hpp>
#include <optional>
#if ALPHA_EDITOR
#include <Alpha/Engine/SaveFile.hpp>
#if ALPHA_PLAY_MODULE
#include <Alpha/Engine/LiveScreen.hpp>
#endif
#endif
#endif

namespace Alpha::Engine::UI {
struct EmptyHud {
    Status start(Runtime&) { return {}; }
    Status update(Runtime&, float, const auto&) { return {}; }
};

#if ALPHA_SCREEN || (defined(ALPHA_SCREEN_PATH) && __has_include(<Alpha/Engine/LuaUI.hpp>))
class LuaHud {
#if ALPHA_PLAY_MODULE && ALPHA_EDITOR
    std::optional<LiveScreen> screen_;
public:
    Result<unsigned> reloadUI(Runtime& runtime, std::string_view source, float dt) {
        const bool creating = !screen_;
        if (creating) screen_.emplace("src/ui.lua");
        auto* target = &*screen_;
        auto result = LiveScreen::reload(runtime.ui(), {&target, 1}, source, dt);
        if (!result && creating) screen_.reset();
        return result;
    }
#else
    std::optional<LuaScreen> screen_;
#endif
public:
    Status start(Runtime& runtime) {
#if ALPHA_EDITOR
        screen_.reset();
        std::error_code ec;
        if (!std::filesystem::exists(ALPHA_SCREEN_PATH, ec) && !ec) return {};
        auto source = readDocumentFile(ALPHA_SCREEN_PATH);
        if (!source) return fail(source.error());
#if ALPHA_PLAY_MODULE
        return screen_.emplace("src/ui.lua").open(runtime.ui(), *source);
#else
        return screen_.emplace(runtime.ui()).open(source->data(), unsigned(source->size()), {"src/", "ui.lua"});
#endif
#else
        return openHud(screen_.emplace(runtime.ui()));
#endif
    }
    Status update([[maybe_unused]] Runtime& runtime, float dt, [[maybe_unused]] const auto& scenes) {
        if (!screen_) return {};
#if ALPHA_EDITOR
        if constexpr (requires { scenes.view; })
            runtime.ui().setViewport({scenes.view.x, scenes.view.y, int(scenes.view.width), int(scenes.view.height)});
#endif
        return screen_->update(dt);
    }
};
using DefaultHud = LuaHud;
#else
using DefaultHud = EmptyHud;
#endif

template<class Settings>
struct HudFor { using Type = DefaultHud; };

template<class Settings> requires requires { typename Settings::Hud; }
struct HudFor<Settings> { using Type = typename Settings::Hud; };
}
