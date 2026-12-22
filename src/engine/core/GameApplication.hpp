#pragma once

#include <Alpha/Engine/Game.hpp>
#include <concepts>
#if ALPHA_PACKED_GAME
#include <Alpha/Engine/FrameClock.hpp>
#include <Alpha/Engine/detail/SessionStorage.hpp>
#include <stdio.h>
#else
#include <Alpha/Engine/GameLoop.hpp>
#endif

namespace Alpha::Engine::Game {
template<class T>
concept Application = requires(T& app, Runtime& runtime, float dt) {
    { app.start(runtime) } -> std::same_as<Status>;
    { app.frame(runtime, dt) } -> std::same_as<Status>;
};

#if ALPHA_PACKED_GAME
template<Application T>
int runApplication(Runtime& runtime) {
    Alpha::Engine::detail::SessionStorage<T> session;
    auto& app = session.get();
    auto status = app.start(runtime);
    FrameClock clock;
    const bool fixed = !runtime.windows().main();
    while (status && !runtime.shouldQuit())
        status = app.frame(runtime, clock.tick(fixed));
    if (status) return 0;
    auto report = [](const auto& error) {
        if constexpr (requires { error.c_str(); }) printf("%s\n", error.c_str());
        else printf("%s\n", error);
    };
    report(status.error());
    return 1;
}
#else
template<Application T>
int runApplication(int argc, char** argv, const char* title) {
    return launch(argc, argv, title, [](Runtime& runtime, const Launch& options) -> Status {
        T app;
        if (auto status = app.start(runtime); !status) return status;
        auto result = loop(runtime, options, [&](float dt) { return app.frame(runtime, dt); });
        if (!result) return fail(result.error());
        return {};
    });
}
#endif
}

#if ALPHA_PACKED_GAME
#define ALPHA_GAME_MAIN(Type, Title) \
    int Alpha::Engine::runGame(Runtime& runtime) { return Game::runApplication<Type>(runtime); }
#else
#define ALPHA_GAME_MAIN(Type, Title) \
    int main(int argc, char** argv) { return Alpha::Engine::Game::runApplication<Type>(argc, argv, Title); }
#endif
