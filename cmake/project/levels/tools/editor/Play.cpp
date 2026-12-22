#include "PlayApi.hpp"
#include "Game.hpp"

#if defined(_WIN32)
#define ALPHA_PLAY_EXPORT __declspec(dllexport)
#else
#define ALPHA_PLAY_EXPORT __attribute__((visibility("default")))
#endif

extern "C" ALPHA_PLAY_EXPORT const Editor::PlayApi* alphaPlay() {
    using Game = Gameplay::Game;
    static const Editor::PlayApi api{
        7,
        [](std::vector<Editor::ComponentSource>& types) {
            Gameplay::Layout::componentTypes([&]<class T>(const char* name) {
                auto& entry = types.emplace_back();
                entry.value.type = name;
                T defaults{};
                Gameplay::Layout::properties(defaults, [&](const char* key, auto value) {
                    entry.value.fields.push_back({key, double(value)});
                });
#if ALPHA_HAS_STATIC_REFLECTION
                constexpr auto location = std::meta::source_location_of(^^T);
                entry.path = location.file_name();
                entry.line = location.line();
#else
                entry.path = "cmake/SceneComponents.hpp";
#endif
            });
        },
        [](const Editor::PlayApi::Component& component) {
            return Gameplay::Layout::configure(component, nullptr);
        },
        [](Alpha::Engine::GameObject* live, const Editor::PlayApi::Component& component,
           const Gameplay::Layout::Property& property) {
            auto value = property.value;
            if (live)
                Gameplay::Layout::componentTypes([&]<class T>(const char* name) {
                    if (component.type != name)
                        return;
                    if (auto* state = live->getComponent<T>())
                        Gameplay::Layout::properties(*state, [&](const char* key, auto data) {
                            if (property.name == key)
                                value = double(data);
                        });
                });
            return value;
        },
        [](const Gameplay::Layout::Level* levels, unsigned count, unsigned first) -> void* {
            auto* game = new (std::nothrow) Game;
            if (game)
                game->scenes.source(levels, count, first);
            return game;
        },
        [](void* p) { delete static_cast<Game*>(p); },
        [](void* p, Alpha::Engine::Runtime& runtime) { return static_cast<Game*>(p)->start(runtime); },
        [](void* p, Alpha::Engine::Runtime& runtime, float dt) {
            return static_cast<Game*>(p)->frame(runtime, dt);
        },
        [](void* p) { return static_cast<Game*>(p)->scenes.name(); },
        [](void* p) { return static_cast<Game*>(p)->scenes.index(); },
        [](void* p, Alpha::Engine::Runtime& runtime, unsigned i) {
            return static_cast<Game*>(p)->scenes.object(runtime, i);
        },
        [](void* p, Gameplay::Layout::View v) { static_cast<Game*>(p)->scenes.view = v; },
        [](void* p, Alpha::Engine::Runtime& runtime) { return [](auto& game, auto& target) {
            if constexpr (requires { game.paint(target); })
                return game.paint(target);
            else
                return game.scenes.draw(target);
        }(*static_cast<Game*>(p), runtime); }};
    return &api;
}
