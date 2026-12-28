#pragma once

#include "PlayApi.hpp"
#include <Alpha/Engine/GameApplication.hpp>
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

    Game game_{};
    const Level* levels_;
    unsigned count_, first_;

    PlayAdapter(const Level* levels, unsigned count, unsigned first)
        : levels_(levels), count_(count), first_(first) {
        if constexpr (hasSource) game_.scenes.source(levels, count, first);
    }

    static PlayAdapter& instance(void* data) { return *static_cast<PlayAdapter*>(data); }

public:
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
    static Status start(void* data, Runtime& runtime) { return instance(data).game_.start(runtime); }
    static Status frame(void* data, Runtime& runtime, float dt) { return instance(data).game_.frame(runtime, dt); }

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
        if constexpr (requires { { game.paint(runtime) } -> std::same_as<Status>; })
            return game.paint(runtime);
        else if constexpr (requires { { game.scenes.draw(runtime) } -> std::same_as<Status>; })
            return game.scenes.draw(runtime);
        else return {};
    }
};
}
