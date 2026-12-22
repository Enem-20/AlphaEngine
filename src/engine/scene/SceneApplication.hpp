#pragma once

#include <Alpha/Engine/Game.hpp>
#include <concepts>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#if !ALPHA_PS1
#include <cstdlib>
#endif
#if ALPHA_SCREEN || (defined(ALPHA_SCREEN_PATH) && __has_include(<Alpha/Engine/LuaUI.hpp>))
#include <Alpha/Engine/LuaUI.hpp>
#if ALPHA_EDITOR
#include <Alpha/Engine/SaveFile.hpp>
#endif
#define ALPHA_SCENE_OVERLAY 1
#endif

namespace Alpha::Engine::Game {
#if ALPHA_SCREEN
#include <Hud.inc>
#endif

template<class... Systems> struct Uses {};

namespace scene_detail {
template<class T, class... All>
inline constexpr bool once = (0u + ... + unsigned(std::same_as<T, All>)) == 1;

template<class System>
consteval auto dependencies() {
    if constexpr (requires { typename System::Dependencies; })
        return std::type_identity<typename System::Dependencies>{};
    else return std::type_identity<Uses<>>{};
}

template<class Input, class Scenes>
decltype(auto) sample(Input& input, Runtime& runtime, Scenes& scenes) {
    if constexpr (requires { input.read(runtime, scenes); })
        return input.read(runtime, scenes);
    else
        return input.read(runtime);
}

template<class System, class Scenes, class Commands>
consteval bool valid(auto, auto) { return false; }

template<class System, class Scenes, class Commands, class... Deps, class... All>
consteval bool valid(std::type_identity<Uses<Deps...>>, Uses<All...>) {
    constexpr bool starts = requires(System& system, Runtime& runtime, Scenes& scenes, Deps&... deps) {
        { system.start(runtime, scenes, deps...) } -> std::same_as<Status>;
    };
    constexpr bool updates = requires(System& system, Runtime& runtime, Scenes& scenes,
                                      float dt, const Commands& commands, Deps&... deps) {
        { system.update(runtime, scenes, dt, commands, deps...) } -> std::same_as<Status>;
    };
    constexpr bool draws = requires(System& system, Runtime& runtime, Scenes& scenes, Deps&... deps) {
        { system.draw(runtime, scenes, deps...) } -> std::same_as<Status>;
    };
    return ((once<Deps, All...> && once<Deps, Deps...> && !std::same_as<System, Deps>) && ...) &&
           (starts || updates || draws) && (starts || !requires { &System::start; }) &&
           (updates || !requires { &System::update; }) && (draws || !requires { &System::draw; });
}
}

template<class System, class Scenes, class Input, class... All>
concept SceneSystem = std::default_initializable<System> &&
    scene_detail::valid<System, Scenes, std::remove_cvref_t<decltype(scene_detail::sample(std::declval<Input&>(), std::declval<Runtime&>(), std::declval<Scenes&>()))>>(
        scene_detail::dependencies<System>(), Uses<All...>{});

template<class Scenes, class Input, class Settings, class... Systems>
requires ((scene_detail::once<Systems, Systems...> && SceneSystem<Systems, Scenes, Input, Systems...>) && ...)
class SceneApplication {
  public:
    Scenes scenes;

  private:
    Input input_;
    std::optional<std::tuple<Systems...>> systems_;
    unsigned revision_{};
#if ALPHA_SCENE_OVERLAY
    std::optional<UI::LuaScreen> overlay_;
    Status openOverlay(Runtime& runtime) {
#if ALPHA_EDITOR
        std::error_code ec;
        if (!std::filesystem::exists(ALPHA_SCREEN_PATH, ec) && !ec) return {};
        auto source = readDocumentFile(ALPHA_SCREEN_PATH);
        if (!source) return fail(source.error());
        return overlay_.emplace(runtime.ui()).open(source->data(), unsigned(source->size()));
#else
        return overlay_.emplace(runtime.ui()).open(hud);
#endif
    }
#endif
    template<class System, class... Deps>
    Status invoke(auto& phase, std::type_identity<Uses<Deps...>>) {
        return phase(std::get<System>(*systems_), std::get<Deps>(*systems_)...);
    }
    Status run(auto phase) {
        Status status{};
        (void)((revision_ == scenes.revision() &&
                (status = invoke<Systems>(phase, scene_detail::dependencies<Systems>())).has_value()) && ...);
        return status;
    }
    Status attach(Runtime& runtime) {
        systems_.emplace();
        revision_ = scenes.revision();
        auto status = run([&](auto& system, auto&... deps) -> Status {
            if constexpr (requires { system.start(runtime, scenes, deps...); })
                return system.start(runtime, scenes, deps...);
            else return {};
        });
        if (status && revision_ != scenes.revision()) status = fail("Scene changed during system startup");
        if (!status) systems_.reset();
        return status;
    }
    Status sync(Runtime& runtime) {
        if constexpr (sizeof...(Systems) != 0) {
            if (!systems_ || revision_ != scenes.revision()) return attach(runtime);
        }
        return {};
    }
    Status updateScene(Runtime& runtime, float dt) {
        if constexpr (requires { Settings::updateScene(runtime, scenes, dt); })
            return Settings::updateScene(runtime, scenes, dt);
        else return scenes.update(runtime, dt);
    }
    Status update(Runtime& runtime, float dt, const auto& commands) {
        if constexpr (sizeof...(Systems) == 0) return updateScene(runtime, dt);
        else {
            if (auto status = sync(runtime); !status) return status;
            if (auto status = updateScene(runtime, dt); !status) return status;
            auto status = run([&](auto& system, auto&... deps) -> Status {
                if constexpr (requires { system.update(runtime, scenes, dt, commands, deps...); })
                    return system.update(runtime, scenes, dt, commands, deps...);
                else return {};
            });
            if (!status) return status;
            return sync(runtime);
        }
    }

  public:
    Status start(Runtime& runtime) {
        systems_.reset();
#if ALPHA_SCENE_OVERLAY
        if (auto result = openOverlay(runtime); !result) return result;
#endif
        if constexpr (requires { scenes.pixelsPerUnit; })
            scenes.pixelsPerUnit = Settings::pixelsPerUnit;
#if !ALPHA_PS1 && !ALPHA_EDITOR
        if constexpr (requires { Settings::sceneVariable; }) {
            if (const char* name = std::getenv(Settings::sceneVariable)) {
                if (auto status = scenes.load(runtime, name); !status) return status;
                return sync(runtime);
            }
        }
#endif
        if (auto status = scenes.start(runtime); !status) return status;
        return sync(runtime);
    }
    Status paint(Runtime& runtime) {
        if (auto status = sync(runtime); !status) return status;
        if (auto status = scenes.draw(runtime); !status) return status;
        return run([&](auto& system, auto&... deps) -> Status {
            if constexpr (requires { system.draw(runtime, scenes, deps...); })
                return system.draw(runtime, scenes, deps...);
            else return {};
        });
    }
    Status frame(Runtime& runtime, float dt) {
        decltype(auto) commands = scene_detail::sample(input_, runtime, scenes);
        if constexpr (requires { commands.scene; }) {
            if (commands.scene >= 0 && unsigned(commands.scene) < scenes.count()) {
                if (auto result = scenes.load(runtime, unsigned(commands.scene)); !result) return result;
            }
        }
        if (auto result = update(runtime, dt, commands); !result) return result;
#if ALPHA_SCENE_OVERLAY
        if (overlay_) {
#if ALPHA_EDITOR
            runtime.ui().setViewport({scenes.view.x, scenes.view.y, int(scenes.view.width), int(scenes.view.height)});
#endif
            if (auto status = overlay_->update(dt); !status) return status;
        }
#endif
        return runtime.tick(dt, true, [&] { return paint(runtime); });
    }
};
}
