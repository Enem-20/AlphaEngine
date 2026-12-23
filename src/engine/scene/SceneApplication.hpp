#pragma once

#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/SceneResources.hpp>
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

namespace scene_detail {
template<class Input, class Scenes>
decltype(auto) sample(Input& input, Runtime& runtime, Scenes& scenes) {
    if constexpr (requires { input.read(runtime, scenes); })
        return input.read(runtime, scenes);
    else
        return input.read(runtime);
}

}

template<class System, class Scenes, class Input, class... All>
concept SceneSystem = std::default_initializable<System> &&
    scene_detail::valid<System, Scenes, std::remove_cvref_t<decltype(scene_detail::sample(
        std::declval<Input&>(), std::declval<Runtime&>(), std::declval<Scenes&>()))>, All...>();

template<class... Systems>
class SystemPipeline {
    struct Session {
        std::tuple<scene_detail::Resource<Systems>...> resources;
        std::tuple<Systems...> systems;
    };
    std::optional<Session> session_;
    unsigned revision_{};

    template<bool... Enabled>
    Status run(auto& scenes, auto invoke) {
        Status status{};
        auto step = [&]<class S, bool enabled>() {
            if constexpr (enabled) {
                if (revision_ != scenes.revision()) return false;
                status = invoke(std::get<S>(session_->systems));
                return status.has_value();
            } else return true;
        };
        (void)(step.template operator()<Systems, Enabled>() && ...);
        return status;
    }
    template<class Scenes>
    Status attach(Runtime& runtime, Scenes& scenes) {
        session_.emplace();
        revision_ = scenes.revision();
        auto status = run<(requires { &Systems::start; })...>(scenes, [&]<class S>(S& system) -> Status {
            using Access = decltype(scene_detail::Lifecycle<Scenes>::match(&S::start));
            return Access::call(session_->resources, [&](auto&... data) {
                return system.start(runtime, scenes, data...);
            });
        });
        if (status && revision_ != scenes.revision()) status = fail("Scene changed during system startup");
        if (!status) {
            session_.reset();
            if constexpr (requires { scenes.abortActivation(runtime); }) scenes.abortActivation(runtime);
        }
        return status;
    }

  public:
    Status sync(Runtime& runtime, auto& scenes) {
        if constexpr (sizeof...(Systems) != 0) {
            if constexpr (requires { scenes.loaded(); })
                if (!scenes.loaded()) return fail("No scene is active");
            if (!session_ || revision_ != scenes.revision()) return attach(runtime, scenes);
        }
        return {};
    }
    void reset() { session_.reset(); }

    template<class Scenes, class Commands>
    Status update(Runtime& runtime, Scenes& scenes, float dt, const Commands& commands) {
        auto status = run<(requires { &Systems::update; })...>(scenes, [&]<class S>(S& system) -> Status {
            using Access = decltype(scene_detail::Update<Scenes, Commands>::match(&S::update));
            return Access::call(session_->resources, [&](auto&... data) {
                return system.update(runtime, scenes, dt, commands, data...);
            });
        });
        if (!status) return status;
        return sync(runtime, scenes);
    }

    template<class Scenes>
    Status draw(Runtime& runtime, Scenes& scenes) {
        return run<(requires { &Systems::draw; })...>(scenes, [&]<class S>(S& system) -> Status {
            using Access = decltype(scene_detail::Lifecycle<Scenes>::match(&S::draw));
            return Access::call(session_->resources, [&](auto&... data) {
                return system.draw(runtime, scenes, data...);
            });
        });
    }
};

template<class... Systems>
struct SystemRegistry {
    using Order = scene_detail::SystemOrder<Systems...>;
    template<template<class...> class Target>
    using Ordered = decltype(Order::template apply<Target>(std::index_sequence_for<Systems...>{}));
    using Pipeline = Ordered<SystemPipeline>;
    template<class Scenes, class Input>
    static constexpr bool valid = ((scene_detail::once<Systems, Systems...> &&
                                    SceneSystem<Systems, Scenes, Input, Systems...>) && ...);
};

template<class Scenes, class Input, class Settings, class... Systems>
requires SystemRegistry<Systems...>::template valid<Scenes, Input>
class SceneApplication {
  public:
    Scenes scenes;

  private:
    Input input_;
    typename SystemRegistry<Systems...>::Pipeline systems_;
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
    Status updateScene(Runtime& runtime, float dt) {
        if constexpr (requires { Settings::updateScene(runtime, scenes, dt); })
            return Settings::updateScene(runtime, scenes, dt);
        else return scenes.update(runtime, dt);
    }
    Status update(Runtime& runtime, float dt, const auto& commands) {
        if constexpr (sizeof...(Systems) == 0) return updateScene(runtime, dt);
        else {
            if (auto status = systems_.sync(runtime, scenes); !status) return status;
            if (auto status = updateScene(runtime, dt); !status) return status;
            return systems_.update(runtime, scenes, dt, commands);
        }
    }

  public:
    Status start(Runtime& runtime) {
        systems_.reset();
        if constexpr (requires { scenes.prepareWith(&Settings::prepareScene); })
            scenes.prepareWith(&Settings::prepareScene);
#if ALPHA_SCENE_OVERLAY
        if (auto result = openOverlay(runtime); !result) return result;
#endif
        if constexpr (requires { scenes.pixelsPerUnit; })
            scenes.pixelsPerUnit = Settings::pixelsPerUnit;
#if !ALPHA_PS1 && !ALPHA_EDITOR
        if constexpr (requires { Settings::sceneVariable; }) {
            if (const char* name = std::getenv(Settings::sceneVariable)) {
                if (auto status = scenes.load(runtime, name); !status) return status;
                return systems_.sync(runtime, scenes);
            }
        }
#endif
        if (auto status = scenes.start(runtime); !status) return status;
        return systems_.sync(runtime, scenes);
    }
    Status paint(Runtime& runtime) {
        if (auto status = systems_.sync(runtime, scenes); !status) return status;
        if (auto status = scenes.draw(runtime); !status) return status;
        return systems_.draw(runtime, scenes);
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

template<class Scenes, class Input, class Settings, class... Systems>
auto application(SystemRegistry<Systems...>) -> SceneApplication<Scenes, Input, Settings, Systems...>;

template<class Scenes, class Input, class Settings, class Registry>
using RegisteredApplication = decltype(application<Scenes, Input, Settings>(Registry{}));
}
