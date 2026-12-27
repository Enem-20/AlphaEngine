#pragma once

#include <Alpha/Engine/detail/GameArenas.hpp>
#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/SceneResources.hpp>
#include <limits>
#include <optional>
#include <new>
#include <cstddef>
#include <tuple>
#include <type_traits>
#include <utility>
#if !ALPHA_PS1
#include <cstdlib>
#endif
#include <Alpha/Engine/GameHud.hpp>
#if ALPHA_PS1 && ALPHA_PACKED_GAME
#include <Alpha/Engine/detail/ArchiveStartup.hpp>
#endif

namespace Alpha::Engine::Game {

namespace scene_detail {
template<class T>
class SessionSlots {
    std::optional<T> local_;
    T* extra_{};
    T* current_{};
    T* running_{};

    void discard(T* item) {
        if (!item) return;
        if (item == extra_) {
#if ALPHA_PS1
            extra_->~T();
            detail::sceneArena().release(std::exchange(extra_, nullptr));
#else
            delete std::exchange(extra_, nullptr);
#endif
        } else local_.reset();
    }

public:
    SessionSlots() = default;
    SessionSlots(const SessionSlots&) = delete;
    ~SessionSlots() { discard(extra_); }
    T* operator->() const { return current_; }
    explicit operator bool() const { return current_ != nullptr; }
    void reset() { discard(std::exchange(current_, nullptr)); }

    Status replace(auto&& initialize) {
        T* next{};
        if (!local_) next = &local_.emplace();
        else {
            if (extra_) return fail("Scene transition already in progress");
#if ALPHA_PS1
            static_assert(alignof(T) <= alignof(std::max_align_t));
            auto* memory = detail::sceneArena().allocate(sizeof(T));
            if (!memory) return fail("Insufficient memory for scene transition");
            next = extra_ = ::new (memory) T{};
#else
            next = extra_ = new (std::nothrow) T{};
            if (!next) return fail("Insufficient memory for scene transition");
#endif
        }
        auto* previous = std::exchange(current_, next);
        auto result = initialize();
        if (!result) discard(std::exchange(current_, previous));
        else if (previous != running_) discard(previous);
        return result;
    }

    Status invoke(auto&& action) {
        auto* previous = std::exchange(running_, current_);
        auto result = action();
        auto* finished = std::exchange(running_, previous);
        if (finished != current_) discard(finished);
        return result;
    }
};

template<class Input, class Scenes>
decltype(auto) sample(Input& input, Runtime& runtime, Scenes& scenes) {
    if constexpr (requires { input.read(runtime, scenes); })
        return input.read(runtime, scenes);
    else
        return input.read(runtime);
}

}

template<class Scenes, class Settings, class Commands>
struct SceneStep {
    static constexpr Phase phase = Phase::Simulation;
    static constexpr int order = std::numeric_limits<int>::min();
    Status update(Runtime& runtime, Scenes& scenes, float dt, const Commands&) {
        if constexpr (requires { Settings::updateScene(runtime, scenes, dt); })
            return Settings::updateScene(runtime, scenes, dt);
        else return scenes.update(runtime, dt);
    }
};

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
    scene_detail::SessionSlots<Session> session_;
    unsigned revision_{};

    template<bool... Enabled>
    Status run(auto& scenes, auto invoke) {
        Status status{};
        const auto revision = revision_;
        auto step = [&]<class S, bool enabled>() {
            if constexpr (enabled) {
                if (revision != scenes.revision()) return false;
                auto result = invoke(std::get<S>(session_->systems));
                if (result) return true;
                status = std::move(result);
                return false;
            } else return true;
        };
        (void)(step.template operator()<Systems, Enabled>() && ...);
        return status;
    }
    template<class Scenes>
    Status initialize(Runtime& runtime, Scenes& scenes) {
        revision_ = scenes.revision();
        auto status = run<scene_detail::Hooks<Systems>::starts...>(scenes, [&]<class S>(S& system) -> Status {
            using Access = decltype(scene_detail::Lifecycle<Scenes>::match(&S::start));
            return Access::call(session_->resources, [&](auto&... data) {
                return system.start(runtime, scenes, data...);
            });
        });
        if (status && revision_ != scenes.revision()) status = fail("Scene changed during system startup");
        return status;
    }

  public:
    template<class Pending, class Budget>
    static Status prepare(const Pending& pending, Budget& budget) {
        Status result{};
        auto check = [&]<class S>() {
            if constexpr (scene_detail::Hooks<S>::prepares)
                result = S::prepare(pending, budget);
            return result.has_value();
        };
        (void)(check.template operator()<Systems>() && ...);
        return result;
    }

    Status activate(Runtime& runtime, auto& scenes) {
        const auto previous = revision_;
        Runtime::CreationScope scope{};
        if constexpr (requires { scenes.activationScope(); }) scope = scenes.activationScope();
        auto status = runtime.withObjectRollback([&] {
            return session_.replace([&] { return initialize(runtime, scenes); });
        }, scope);
        if (!status) revision_ = previous;
        return status;
    }

    Status sync(Runtime& runtime, auto& scenes) {
        if constexpr (sizeof...(Systems) != 0) {
            if constexpr (requires { scenes.loaded(); })
                if (!scenes.loaded()) return fail("No scene is active");
            if (!session_ || revision_ != scenes.revision()) {
                session_.reset();
                auto status = activate(runtime, scenes);
                if constexpr (requires { scenes.abortActivation(runtime); })
                    if (!status) scenes.abortActivation(runtime);
                return status;
            }
        }
        return {};
    }
    void reset() { session_.reset(); }

    template<class Scenes, class Commands>
    Status update(Runtime& runtime, Scenes& scenes, float dt, const Commands& commands) {
        auto status = session_.invoke([&] {
            return run<scene_detail::Hooks<Systems>::updates...>(scenes, [&]<class S>(S& system) -> Status {
                using Access = decltype(scene_detail::Update<Scenes, Commands>::match(&S::update));
                return Access::call(session_->resources, [&](auto&... data) {
                    return system.update(runtime, scenes, dt, commands, data...);
                });
            });
        });
        if (!status) return status;
        return sync(runtime, scenes);
    }

    template<class Scenes>
    Status draw(Runtime& runtime, Scenes& scenes) {
        return session_.invoke([&] {
            return run<scene_detail::Hooks<Systems>::draws...>(scenes, [&]<class S>(S& system) -> Status {
                using Access = decltype(scene_detail::Lifecycle<Scenes>::match(&S::draw));
                return Access::call(session_->resources, [&](auto&... data) {
                    return system.draw(runtime, scenes, data...);
                });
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
    using Commands = std::remove_cvref_t<decltype(scene_detail::sample(
        std::declval<Input&>(), std::declval<Runtime&>(), std::declval<Scenes&>()))>;
    using Step = SceneStep<Scenes, Settings, Commands>;
    using Pipeline = std::conditional_t<sizeof...(Systems) == 0, SystemPipeline<>,
                                        typename SystemRegistry<Step, Systems...>::Pipeline>;
    Pipeline systems_;
    [[no_unique_address]] typename UI::HudFor<Settings>::Type hud_;

    Status update(Runtime& runtime, float dt, const Commands& commands) {
        if constexpr (sizeof...(Systems) == 0) return Step{}.update(runtime, scenes, dt, commands);
        else {
            if (auto status = systems_.sync(runtime, scenes); !status) return status;
            return systems_.update(runtime, scenes, dt, commands);
        }
    }

  public:
    Status start(Runtime& runtime) {
#if ALPHA_PS1 && ALPHA_PACKED_GAME
        constexpr bool prefetch = detail::needsBufferedArchive<Scenes, Systems...>();
        detail::ArchiveStartup startup(prefetch);
#endif
        if constexpr (!requires { scenes.bindSystems(systems_); }) systems_.reset();
        if constexpr (sizeof...(Systems) && requires { scenes.bindSystems(systems_); }) {
            scenes.bindSystems(systems_);
            scenes.prepareWith([](const typename Scenes::Pending& pending, typename Scenes::BodyBudget& budget) -> Status {
                if constexpr (requires { Settings::prepareScene(pending, budget); })
                    if (auto result = Settings::prepareScene(pending, budget); !result) return result;
                return Pipeline::prepare(pending, budget);
            });
        } else if constexpr (requires { scenes.prepareWith(&Settings::prepareScene); })
            scenes.prepareWith(&Settings::prepareScene);
        if (auto result = hud_.start(runtime); !result) return result;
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
        if (auto result = hud_.update(runtime, dt, scenes); !result) return result;
        return runtime.tick(dt, true, [&] { return paint(runtime); });
    }
};

template<class Scenes, class Input, class Settings, class... Systems>
auto application(SystemRegistry<Systems...>) -> SceneApplication<Scenes, Input, Settings, Systems...>;

template<class Scenes, class Input, class Settings, class Registry>
using RegisteredApplication = decltype(application<Scenes, Input, Settings>(Registry{}));
}
