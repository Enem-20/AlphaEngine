#pragma once
#include <Alpha/Engine/Game.hpp>

namespace Alpha::Engine::Game {
template<class T, class Host = Runtime>
Status runApplication(Host& runtime) {
    // Let the cartridge linker account for application storage. Large
    // systems on the call stack would evade its RAM/stack overlap check.
    alignas(T) static unsigned char storage[sizeof(T)];
    static bool running{};
    if (running) return fail("Application already running");
    running = true;
    T& app = *::new (storage) T{};
    struct Release {
        T& value;
        ~Release() { value.~T(); running = false; }
    } release{app};
    auto info = runtime.graphicsInfo();
    if (!info) return fail(info.error());
    const float dt = info->refreshRate == 50 ? 1.f / 50 : 1.f / 60;
    auto status = app.start(runtime);
    while (status && !runtime.shouldQuit()) status = app.frame(runtime, dt);
    return status;
}
template<class T, class Host = Runtime>
Status launch(Config config = {}) {
    auto game = Host::create(config);
    if (!game) return fail(game.error());
    auto status = runApplication<T>(*game);
    auto shutdown = game->shutdown();
    return status ? shutdown : status;
}
}
#define ALPHA_GAME_MAIN(Type, Title) \
    extern "C" void alphaMain() { (void)Alpha::Engine::Game::launch<Type>(); }
