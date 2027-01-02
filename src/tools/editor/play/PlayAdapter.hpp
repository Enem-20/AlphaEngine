#pragma once

#include "PlayApi.hpp"
#include <Alpha/Engine/GameApplication.hpp>
#if ALPHA_PLAY_MODULE
#include <Alpha/Engine/LivePanels.hpp>
#include <Alpha/Engine/PlayerPorts.hpp>
#include <memory>
#endif
#include <new>

namespace Editor {
template<Alpha::Engine::Game::Application Game>
class PlayAdapter {
    using Runtime = PlayApi::Runtime;
    using Status = PlayApi::Status;
    using Level = Alpha::Engine::Levels::Level;
    using View = Alpha::Engine::Levels::View;
    using Object = Alpha::Engine::GameObject;
    static constexpr bool hasSource = requires(Game& game, const Level* levels, unsigned count, unsigned first) {
        game.scenes.source(levels, count, first);
    };

#if ALPHA_PLAY_MODULE
    using Panels = Alpha::Engine::UI::LivePanels;
    Panels panels_;
    std::unique_ptr<Alpha::Engine::PlayerRouting> devices_;
#endif
    Game game_{};
    const Level* levels_;
    unsigned count_, first_;

    PlayAdapter(const Level* levels, unsigned count, unsigned first)
        : levels_(levels), count_(count), first_(first) {
        if constexpr (hasSource) game_.scenes.source(levels, count, first);
    }

    static PlayAdapter& instance(void* data) { return *static_cast<PlayAdapter*>(data); }

public:
#if ALPHA_PLAY_MODULE
    using PanelScope = Panels::Scope;
    static Panels& panels(void* data) { return instance(data).panels_; }
    static auto& devices(void* data) { return instance(data).devices_; }
    static Alpha::Engine::Result<unsigned> reloadPanels(void* data,
                                                        std::span<const std::pair<std::string, std::string>> texts) {
        return panels(data).reload(texts);
    }
    static Alpha::Engine::Result<unsigned> reloadUI(void* data, Runtime& runtime, std::string_view path,
                                                    std::string_view source, float dt) {
        Panels::Scope scope(panels(data));
        auto& game = instance(data).game_;
        if constexpr (requires { game.reloadUI(runtime, path, source, dt); })
            return game.reloadUI(runtime, path, source, dt);
        return 0;
    }
#endif
    static Game& debugGame(void* data) { return instance(data).game_; }
    static void* create(const Level* levels, unsigned count, unsigned first) {
        if (count && (!levels || first >= count)) return nullptr;
        if (!count && (first || hasSource)) return nullptr;
        return new (std::nothrow) PlayAdapter(levels, count, first);
    }
    static void destroy(void* data) { delete static_cast<PlayAdapter*>(data); }
    static void rebind(void* data) noexcept {
        auto& game = instance(data).game_;
        if constexpr (requires { { game.rebindSystems() } noexcept -> std::same_as<void>; }) game.rebindSystems();
    }
    static Status start(void* data, Runtime& runtime) {
#if ALPHA_PLAY_MODULE
        Panels::Scope scope(panels(data));
        Alpha::Engine::PlayerRouting::Scope routes(devices(data).get());
#endif
        return instance(data).game_.start(runtime);
    }
    static Status frame(void* data, Runtime& runtime, float dt) {
#if ALPHA_PLAY_MODULE
        Panels::Scope scope(panels(data));
        Alpha::Engine::PlayerRouting::Scope routes(devices(data).get());
#endif
        return instance(data).game_.frame(runtime, dt);
    }

    static unsigned index(void* data) {
        auto& app = instance(data);
        if constexpr (requires { { app.game_.scenes.index() } -> std::convertible_to<unsigned>; }) {
            const unsigned current = app.game_.scenes.index();
            if (current < app.count_) return current;
        }
        return app.first_;
    }
    static const char* scene(void* data) {
        auto& app = instance(data);
        if constexpr (requires { { app.game_.scenes.name() } -> std::convertible_to<const char*>; })
            if (const char* name = app.game_.scenes.name()) return name;
        if (app.count_)
            if (const char* name = app.levels_[index(data)].name) return name;
        return "Game";
    }
    static Object* object(void* data, Runtime& runtime, unsigned i) {
        auto& game = instance(data).game_;
        if constexpr (requires { { game.scenes.object(runtime, i) } -> std::convertible_to<Object*>; })
            return game.scenes.object(runtime, i);
        else return nullptr;
    }
    static void view(void* data, View value) {
        auto& game = instance(data).game_;
        if constexpr (requires { game.scenes.view = value; }) game.scenes.view = value;
    }
    static Status paint(void* data, Runtime& runtime) {
        auto& game = instance(data).game_;
#if ALPHA_PLAY_MODULE
        // A paused frame skips the normal hierarchy update. Propagate live
        // parent edits even if Scene owns presentation instead of Play.
        if constexpr (requires { { game.scenes.sync(runtime) } -> std::same_as<Status>; }) {
            if (auto status = game.scenes.sync(runtime); !status) return status;
        } else if constexpr (requires { game.scenes.sync(runtime); }) {
            game.scenes.sync(runtime);
        }
        if (!runtime.gameViewVisible()) return {};
        Panels::Scope scope(panels(data));
#endif
        if constexpr (requires { { game.paint(runtime) } -> std::same_as<Status>; })
            return game.paint(runtime);
        else if constexpr (requires { { game.scenes.draw(runtime) } -> std::same_as<Status>; })
            return game.scenes.draw(runtime);
        else return {};
    }
};
}
