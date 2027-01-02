#pragma once

#include <Alpha/Engine/detail/GameArenas.hpp>
#include <Alpha/Engine/Game.hpp>
#if ALPHA_SCENE_FIXED_HZ || ALPHA_PLAY_MODULE
#include <Alpha/Engine/Simulation.hpp>
#endif
#include <Alpha/Engine/SceneResources.hpp>
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE && (ALPHA_EDITOR || ALPHA_SCENE_SPLIT_SCREEN)
#include <Alpha/Engine/SceneViews.hpp>
#endif
#include <limits>
#include <optional>
#include <new>
#include <cstddef>
#include <tuple>
#include <type_traits>
#include <utility>
#if !ALPHA_PS1
#include <cstdlib>
#if ALPHA_EDITOR || ALPHA_PLAY_MODULE
#include <array>
#endif
#endif
#include <Alpha/Engine/GameHud.hpp>
#if ALPHA_PS1 && ALPHA_PACKED_GAME
#include <Alpha/Engine/detail/ArchiveStartup.hpp>
#endif

namespace Alpha::Engine::Game {

namespace scene_detail {
#if !ALPHA_PS1
template<class T>
consteval std::string_view profileName() {
#if defined(_MSC_VER) && !defined(__clang__)
    std::string_view name = __FUNCSIG__;
    name.remove_prefix(name.find("profileName<") + 12);
    name = name.substr(0, name.rfind(">(void)"));
#else
    std::string_view name = __PRETTY_FUNCTION__;
    name.remove_prefix(name.find("T = ") + 4);
    name = name.substr(0, name.find_first_of(";]"));
#endif
    name = name.substr(0, name.find('<'));
    return name.substr(name.find_last_of(": ") + 1);
}

template<class System>
consteval std::string_view profilePhase() {
    constexpr auto phase = phaseOf<System>();
    if (phase >= Phase::Rendering) return "Rendering";
    if (phase >= Phase::Camera) return "Camera";
    if (phase >= Phase::Animation) return "Animation";
    if (phase >= Phase::Physics) return "Physics";
    if (phase >= Phase::Simulation) return "Simulation";
    return "Input";
}
#endif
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
    T& operator*() const { return *current_; }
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

template<class System>
decltype(auto) inputFor(const auto& commands) {
    if constexpr (requires { commands.forSystem(std::type_identity<System>{}); })
        return commands.forSystem(std::type_identity<System>{});
    else return (commands);
}

template<class Input, class Scenes>
using Commands = std::remove_cvref_t<decltype(sample(
    std::declval<Input&>(), std::declval<Runtime&>(), std::declval<Scenes&>()))>;

template<class System, class Commands>
using SystemInput = std::remove_cvref_t<decltype(inputFor<System>(std::declval<const Commands&>()))>;

}

template<class Scenes, class Settings, class Commands>
struct SceneStep {
    using Input = scene_detail::SystemInput<SceneStep, Commands>;
    static constexpr Phase phase = Phase::Simulation;
    static constexpr int order = std::numeric_limits<int>::min();
    Status update(Runtime& runtime, Scenes& scenes, float dt, const Input&) {
        if constexpr (requires { Settings::updateScene(runtime, scenes, dt); })
            return Settings::updateScene(runtime, scenes, dt);
        else return scenes.update(runtime, dt);
    }
};

template<class System, class Scenes, class Commands, class... All>
concept SceneSystemFor = std::default_initializable<System> &&
    scene_detail::valid<System, Scenes, scene_detail::SystemInput<System, Commands>, All...>();

template<class System, class Scenes, class Input, class... All>
concept SceneSystem = SceneSystemFor<System, Scenes, scene_detail::Commands<Input, Scenes>, All...>;

template<class T>
concept SeededSystem = requires(T& value, unsigned seed) {
    { value.simulationSeed(seed) } -> std::same_as<void>;
};

template<class... Systems>
class SystemPipeline {
    static_assert([] {
        if constexpr ((scene_detail::HasDependencies<Systems> || ...)) {
            constexpr auto order = scene_detail::SystemOrder<Systems...>::plan;
            if (!order.valid) return false;
            for (unsigned i = 0; i < sizeof...(Systems); ++i)
                if (order.indices[i] != i) return false;
        }
        return true;
    }(), "Invalid system dependencies. Use SystemRegistry<...>::Pipeline with matching phases and priorities.");

    struct Session {
        std::tuple<scene_detail::Resource<Systems>...> resources;
        std::tuple<Systems...> systems;
    };
    scene_detail::SessionSlots<Session> session_;
    static constexpr bool seeded = (SeededSystem<Systems> || ...);
    struct NoSeed {};
    [[no_unique_address]] std::conditional_t<seeded, std::optional<unsigned>, NoSeed> seed_;
    unsigned revision_{};
#if !ALPHA_PS1 && (ALPHA_EDITOR || ALPHA_PLAY_MODULE)
    static constexpr std::array toggleable_{
        (scene_detail::Hooks<Systems>::updates || scene_detail::Hooks<Systems>::draws)..., true};
    std::array<bool, sizeof...(Systems) ? sizeof...(Systems) : 1> disabled_{};
#endif

    static auto objectScope(Runtime& runtime, auto& scenes) {
        if constexpr (requires { scenes.objectScope(runtime); }) return scenes.objectScope(runtime);
        else return nullptr;
    }

    template<class S>
    static Status updateResources(Session& session, float dt) {
        return scene_detail::UpdateAccess<S>::call(session.resources, [&](auto&... data) {
            return S::update(dt, data...);
        });
    }

#if !ALPHA_PS1
    using Types = std::tuple<Systems...>;
    template<std::size_t First, std::size_t... I>
    Status parallel(Runtime& runtime, float dt, std::index_sequence<I...>) {
        using Task = Status (*)(Session&, float);
        constexpr Task tasks[]{&updateResources<std::tuple_element_t<First + I, Types>>...};
        constexpr auto phase = scene_detail::profilePhase<std::tuple_element_t<First, Types>>();
        // Only the owner writes to FrameProfiler. Charge wall time once per batch.
        auto zone = FrameProfiler::zone(runtime, phase, "Parallel systems");
        auto& current = *session_;
        Status results[sizeof...(I)]{};
        auto run = [&](std::size_t i) {
#if ALPHA_EDITOR || ALPHA_PLAY_MODULE
            if (disabled_[First + i]) return;
#endif
            results[i] = tasks[i](current, dt);
        };
        auto& jobs = runtime.jobs();
        if (jobs.workerCount() == 1) (run(I), ...);
        else if (auto status = jobs.parallelFor(sizeof...(I), run, 1); !status) return status;
        // Dispatch completion order cannot change which error is reported.
        for (auto& result : results) if (!result) return std::move(result);
        return {};
    }

    template<std::size_t First = 0>
    Status batches(Runtime& runtime, auto& scenes, unsigned revision, float dt, auto& invoke) {
        if constexpr (First < sizeof...(Systems)) {
            if (revision != scenes.revision()) return {};
            using S = std::tuple_element_t<First, Types>;
            constexpr auto width = scene_detail::batchSize<Types, First>();
            if constexpr (width > 1) {
                auto status = parallel<First>(runtime, dt, std::make_index_sequence<width>{});
                if (!status) return status;
            } else if constexpr (scene_detail::Hooks<S>::updates) {
#if ALPHA_EDITOR || ALPHA_PLAY_MODULE
                if (disabled_[First]) return batches<First + width>(runtime, scenes, revision, dt, invoke);
#endif
                if (auto status = invoke(std::get<S>(session_->systems)); !status) return status;
            }
            return batches<First + width>(runtime, scenes, revision, dt, invoke);
        } else return {};
    }
#endif

    template<bool Startup, bool... Enabled>
    Status run(auto& scenes, auto invoke) {
        Status status{};
        const auto revision = revision_;
#if !ALPHA_PS1 && (ALPHA_EDITOR || ALPHA_PLAY_MODULE)
        unsigned index{};
#endif
        auto step = [&]<class S, bool enabled>() {
#if !ALPHA_PS1 && (ALPHA_EDITOR || ALPHA_PLAY_MODULE)
            if constexpr (!Startup) {
                if (disabled_[index++]) return true;
            }
#endif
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
        // Apply before any startup hook, including replacement scene sessions.
        if constexpr (seeded) if (seed_) {
            auto apply = [&]<class S>(S& system) {
                if constexpr (SeededSystem<S>) system.simulationSeed(*seed_);
            };
            (apply(std::get<Systems>(session_->systems)), ...);
        }
        auto status = run<true, scene_detail::Hooks<Systems>::starts...>(scenes, [&]<class S>(S& system) -> Status {
#if !ALPHA_PS1
            auto zone = FrameProfiler::zone(runtime, "Startup", scene_detail::profileName<S>());
#endif
            if constexpr (scene_detail::ComponentStart<S>) {
                using Query = decltype(scene_detail::startQuery(&S::startEach));
                return Query::visit(scenes, runtime, &S::startEach);
            } else {
                using Access = decltype(scene_detail::Lifecycle<Scenes>::match(&S::start));
                return Access::call(session_->resources, [&](auto&... data) {
                    return system.start(runtime, scenes, data...);
                });
            }
        });
        if (status && revision_ != scenes.revision()) status = fail("Scene changed during system startup");
        return status;
    }

  public:
    void simulationSeed(unsigned value) {
        if constexpr (seeded) seed_ = value;
    }
    void auditSimulation(auto& digest) const {
        if (!session_) return;
        auto audit = [&](const auto& value) {
            if constexpr (requires { value.auditSimulation(digest); }) value.auditSimulation(digest);
        };
        std::apply([&](const auto&... values) { (audit(values), ...); }, session_->systems);
        std::apply([&](const auto&... values) { (audit(values), ...); }, session_->resources);
    }
#if !ALPHA_PS1 && (ALPHA_EDITOR || ALPHA_PLAY_MODULE)
    template<class T> T* debugResource() noexcept {
        using Type = std::remove_cv_t<T>;
        if constexpr (scene_detail::once<Type, scene_detail::Resource<Systems>...>)
            if (session_) return &std::get<Type>(session_->resources);
        return nullptr;
    }
    bool debugEnable(unsigned index, bool enabled) noexcept {
        if (index >= disabled_.size() || !toggleable_[index]) return false;
        disabled_[index] = !enabled;
        return true;
    }
    bool debugEnabled(unsigned index) const noexcept {
        return index < disabled_.size() && !disabled_[index];
    }
    void debugVisit(auto&& visit) const {
        if constexpr (!sizeof...(Systems)) {
            visit(0u, "SceneStep", "Simulation", debugEnabled(0), true);
        } else {
            unsigned index{};
            auto report = [&]<class S>() {
                using Hooks = scene_detail::Hooks<S>;
                constexpr auto phase = Hooks::updates ? scene_detail::profilePhase<S>()
                                                     : Hooks::draws ? "Draw" : "Startup";
                visit(index, scene_detail::profileName<S>(), phase, debugEnabled(index), toggleable_[index]);
                ++index;
            };
            (report.template operator()<Systems>(), ...);
        }
    }
#endif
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

    template<class Settings = void, class Scenes>
    void bind(Scenes& scenes) {
        if constexpr (!requires { scenes.bindSystems(*this); }) reset();
        if constexpr (sizeof...(Systems) && requires { scenes.bindSystems(*this); }) {
            scenes.bindSystems(*this);
            scenes.prepareWith([](const typename Scenes::Pending& pending, typename Scenes::BodyBudget& budget) -> Status {
                if constexpr (requires { Settings::prepareScene(pending, budget); })
                    if (auto result = Settings::prepareScene(pending, budget); !result) return result;
                return prepare(pending, budget);
            });
        } else if constexpr (requires { scenes.prepareWith(&Settings::prepareScene); })
            scenes.prepareWith(&Settings::prepareScene);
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
        [[maybe_unused]] auto owner = objectScope(runtime, scenes);
        auto status = session_.invoke([&] {
#if ALPHA_PS1
            // Keep the callback in place. A named closure copied into run()
            // consumes additional code space on the MIPS compiler.
            return run<false, scene_detail::Hooks<Systems>::updates...>(scenes, [&]<class S>(S& system) -> Status {
#else
            auto invoke = [&]<class S>(S& system) -> Status {
                auto zone = FrameProfiler::zone(runtime, scene_detail::profilePhase<S>(), scene_detail::profileName<S>());
#endif
                using Update = scene_detail::Update<Scenes, scene_detail::SystemInput<S, Commands>>;
                if constexpr (scene_detail::ComponentUpdate<S>) {
                    using Query = decltype(scene_detail::stepQuery(&S::updateEach));
                    auto step = scene_detail::bindStep(&S::updateEach, dt, [&] { return runtime.input(); });
                    return Query::visit(scenes, runtime, step);
                } else if constexpr (scene_detail::ResourceUpdate<S>) {
                    return updateResources<S>(*session_, dt);
                } else if constexpr (Update::template accepts<Systems...>(&S::update)) {
                    using Access = decltype(Update::match(&S::update));
                    return Access::call(session_->resources, [&](auto&... data) {
                        return system.update(runtime, scenes, dt, scene_detail::inputFor<S>(commands), data...);
                    });
                } else {
                    using Access = decltype(scene_detail::TimedUpdate<Scenes>::match(&S::update));
                    return Access::call(session_->resources, [&](auto&... data) {
                        return system.update(runtime, scenes, dt, data...);
                    });
                }
#if ALPHA_PS1
            });
#else
            };
            if constexpr ((scene_detail::ResourceUpdate<Systems> || ...))
                return batches(runtime, scenes, revision_, dt, invoke);
            else return run<false, scene_detail::Hooks<Systems>::updates...>(scenes, invoke);
#endif
        });
        if (!status) return status;
        return sync(runtime, scenes);
    }

    template<class Scenes>
    Status draw(Runtime& runtime, Scenes& scenes) {
        [[maybe_unused]] auto owner = objectScope(runtime, scenes);
        return session_.invoke([&] {
            return run<false, scene_detail::Hooks<Systems>::draws...>(scenes, [&]<class S>(S& system) -> Status {
#if !ALPHA_PS1
                auto zone = FrameProfiler::zone(runtime, "Draw", scene_detail::profileName<S>());
#endif
                using Access = decltype(scene_detail::Lifecycle<Scenes>::match(&S::draw));
                return Access::call(session_->resources, [&](auto&... data) {
                    return system.draw(runtime, scenes, data...);
                });
            });
        });
    }

  private:
    Status paintView(Runtime& runtime, auto& scenes) {
#if !ALPHA_PS1
        auto zone = FrameProfiler::zone(runtime, "Draw", "Scene");
#endif
        if (auto status = scenes.draw(runtime); !status) return status;
#if !ALPHA_PS1
        zone.finish();
#endif
        return draw(runtime, scenes);
    }

  public:
    Status paint(Runtime& runtime, auto& scenes) {
        if (auto status = sync(runtime, scenes); !status) return status;
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE && (ALPHA_EDITOR || ALPHA_SCENE_SPLIT_SCREEN)
        if constexpr (requires { scenes.splitScreen(runtime); scenes.viewPlayer; scenes.viewCamera; }) {
            auto selected = scenes.splitScreen(runtime);
            if (!selected) return fail(selected.error());
            if (*selected) {
                auto paint = [&] { return paintView(runtime, scenes); };
                if constexpr (sizeof...(Systems) != 0)
                    return scene_detail::paintViews(runtime, scenes, **selected, session_->resources, paint);
                else {
                    std::tuple<> empty;
                    return scene_detail::paintViews(runtime, scenes, **selected, empty, paint);
                }
            }
        }
#endif
        return paintView(runtime, scenes);
    }
};

template<class... Systems>
struct SystemRegistry {
    template<class... First>
    using Prepend = SystemRegistry<First..., Systems...>;
    using Order = scene_detail::SystemOrder<Systems...>;
    template<template<class...> class Target>
    using Ordered = decltype(Order::template apply<Target>(std::index_sequence_for<Systems...>{}));
    using Pipeline = Ordered<SystemPipeline>;
    template<class Scenes, class Commands>
    static constexpr bool accepts = Order::plan.valid && ((scene_detail::once<Systems, Systems...> &&
                                      SceneSystemFor<Systems, Scenes, Commands, Systems...>) && ...);
    template<class Scenes, class Input>
    static constexpr bool valid = accepts<Scenes, scene_detail::Commands<Input, Scenes>>;
};

template<class Scenes, class Input, class Settings, class... Systems>
requires SystemRegistry<Systems...>::template valid<Scenes, Input>
class SceneApplication {
  public:
    Scenes scenes;

  private:
    Input input_;
    decltype(auto) sampleInput(Runtime& runtime) {
#if !ALPHA_PS1
        auto zone = FrameProfiler::zone(runtime, "Input", "Sample");
#endif
        return scene_detail::sample(input_, runtime, scenes);
    }
    using Commands = scene_detail::Commands<Input, Scenes>;
    using Step = SceneStep<Scenes, Settings, Commands>;
    using Pipeline = std::conditional_t<sizeof...(Systems) == 0, SystemPipeline<>,
                                        typename SystemRegistry<Step, Systems...>::Pipeline>;
    Pipeline systems_;
    [[no_unique_address]] typename UI::HudFor<Settings>::Type hud_;
#if ALPHA_SCENE_FIXED_HZ || ALPHA_PLAY_MODULE
    SceneSimulation<Commands> simulation_;
#endif

    Status update(Runtime& runtime, float dt, const Commands& commands) {
        if constexpr (requires { commands.scene; }) {
            if (commands.scene >= 0 && unsigned(commands.scene) < scenes.count()) {
                if (auto result = scenes.load(runtime, unsigned(commands.scene)); !result) return result;
            }
        }
        if constexpr (sizeof...(Systems) == 0) {
#if !ALPHA_PS1 && (ALPHA_EDITOR || ALPHA_PLAY_MODULE)
            if (!systems_.debugEnabled(0)) return {};
#endif
#if !ALPHA_PS1
            auto zone = FrameProfiler::zone(runtime, "Simulation", "SceneStep");
#endif
            return Step{}.update(runtime, scenes, dt, scene_detail::inputFor<Step>(commands));
        } else {
            if (auto status = systems_.sync(runtime, scenes); !status) return status;
            return systems_.update(runtime, scenes, dt, commands);
        }
    }

  public:
    void simulationSeed(unsigned seed) {
        systems_.simulationSeed(seed);
        if constexpr (SeededSystem<Scenes>) scenes.simulationSeed(seed);
        if constexpr (SeededSystem<Input>) input_.simulationSeed(seed);
    }
#if ALPHA_SCENE_FIXED_HZ || ALPHA_PLAY_MODULE
    auto& simulation() noexcept { return simulation_; }
    Status advanceSimulation(Runtime& runtime, float dt) {
        return simulation_.advance(runtime, scenes, dt,
           [&]() -> decltype(auto) { return sampleInput(runtime); },
           [&](float step, const Commands& commands) { return update(runtime, step, commands); },
           [&](StateDigest& digest) {
               systems_.auditSimulation(digest);
               if constexpr (requires { Settings::audit(digest, runtime, scenes); })
                   Settings::audit(digest, runtime, scenes);
           });
    }
#endif
#if !ALPHA_PS1 && (ALPHA_EDITOR || ALPHA_PLAY_MODULE)
    auto& debugSystems() noexcept { return systems_; }
#endif
#if ALPHA_PLAY_MODULE
    Result<unsigned> reloadUI(Runtime& runtime, std::string_view path, std::string_view source, float dt) {
        if (path == "src/ui.lua") {
            if constexpr (requires { hud_.reloadUI(runtime, source, dt); })
                return hud_.reloadUI(runtime, source, dt);
        } else if constexpr (requires { scenes.reloadUI(runtime, path, source, dt); }) {
            return scenes.reloadUI(runtime, path, source, dt);
        }
        return 0;
    }
    void rebindSystems() noexcept {
        if constexpr (requires { scenes.bindSystems(systems_); })
            systems_.template bind<Settings>(scenes);
    }
#endif
    Status start(Runtime& runtime) {
#if ALPHA_SCENE_FIXED_HZ || ALPHA_PLAY_MODULE
        simulation_.reset();
#if ALPHA_SCENE_INTERPOLATION
        if constexpr (requires { Settings::teleportDistance; })
            simulation_.history().teleportDistance(Settings::teleportDistance);
#endif
#endif
#if ALPHA_PS1 && ALPHA_PACKED_GAME
        constexpr bool prefetch = detail::needsBufferedArchive<Scenes, Systems...>();
        detail::ArchiveStartup startup(prefetch);
#endif
        systems_.template bind<Settings>(scenes);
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
        return systems_.paint(runtime, scenes);
    }
    Status frame(Runtime& runtime, float dt) {
#if ALPHA_PLAY_MODULE
        return frameWithOverlay(runtime, dt, [] {});
    }
    Status frameWithOverlay(Runtime& runtime, float dt, auto&& overlay) {
#endif
#if ALPHA_SCENE_FIXED_HZ
        constexpr bool tickScripts = false;
#elif ALPHA_PLAY_MODULE
        const bool tickScripts = !simulation_.replay.playing() && !simulation_.replay.recording();
#else
        constexpr bool tickScripts = true;
#endif
#if ALPHA_SCENE_FIXED_HZ || ALPHA_PLAY_MODULE
        if (!tickScripts) {
            if (auto s = advanceSimulation(runtime, dt); !s) return s;
        } else
#endif
        {
            if (auto result = update(runtime, dt, sampleInput(runtime)); !result) return result;
        }
#if ALPHA_PLAY_MODULE
        if (!runtime.gameViewVisible()) return runtime.tick(dt, tickScripts);
#endif
#if !ALPHA_PS1
        auto hud = FrameProfiler::zone(runtime, "Rendering", "HUD");
#endif
        if (auto result = hud_.update(runtime, dt, scenes); !result) return result;
#if !ALPHA_PS1
        hud.finish();
#endif
        return runtime.tick(dt, tickScripts, [&] {
#if ALPHA_SCENE_FIXED_HZ
            simulation_.prepare(runtime, scenes);
#endif
            auto status = paint(runtime);
#if ALPHA_PLAY_MODULE
            if (status) overlay();
#endif
            return status;
        });
    }
};

template<class Scenes, class Input, class Settings, class... Systems>
auto application(SystemRegistry<Systems...>) -> SceneApplication<Scenes, Input, Settings, Systems...>;

template<class Scenes, class Input, class Settings, class Registry>
using RegisteredApplication = decltype(application<Scenes, Input, Settings>(Registry{}));
}
