#pragma once
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/ScenePhysics.hpp>
#include <Alpha/Engine/ComponentSystems.hpp>

namespace Alpha::Engine {
using GameScriptContext = FixedScriptContext;
namespace Game {
inline constexpr bool canWatchModules = false, hasLua = false, hasUI = true, hasRenderer = true;
inline Result<Runtime> create(const char* executable = nullptr, Config config = {}) {
    return Runtime::create(config, executable);
}

namespace scene_detail {
template<class T> struct ResourceOf {
    struct Empty {};
    using Type = Empty;
};
template<class T> requires requires { typename T::Resource; }
struct ResourceOf<T> { using Type = typename T::Resource; };
}

// Resolve phases, priority and Game::After with the shared compile-time order.
// A single 68000 executes the resulting plan serially.
template<class... Systems> class SystemPipeline {
    using Order = scene_detail::SystemOrder<Systems...>;
    static_assert(Order::plan.valid && (scene_detail::once<Systems, Systems...> && ...),
                  "Duplicate systems, missing dependencies or invalid system order");
    std::tuple<Systems...> systems_;
    std::tuple<typename scene_detail::ResourceOf<Systems>::Type...> resources_{};
    template<class R, class... Data> Status dispatch(R (*fn)(float, Data...), float dt) {
        static_assert((std::is_lvalue_reference_v<Data> && ...), "Resources must be references");
        return detail::invokeChecked(fn, dt, std::get<std::remove_cvref_t<Data>>(resources_)...);
    }
    template<class F, std::size_t... I>
    Status visit(F fn, std::index_sequence<I...>) {
        Status status;
        (void)((status = fn(std::get<Order::plan.indices[I]>(systems_)), bool(status)) && ...);
        return status;
    }
public:
    template<class T> T& resource() { return std::get<T>(resources_); }
    template<class T> T& get() { return std::get<T>(systems_); }
    Status start(auto& runtime) {
        return visit([&](auto& system) -> Status {
            if constexpr (requires { system.start(runtime); })
                return detail::invokeChecked([&] { return system.start(runtime); });
            return {};
        }, std::index_sequence_for<Systems...>{});
    }
    template<class Host, class Records>
    Status update(Host& runtime, float dt, Records& records) {
        return visit([&](auto& system) -> Status {
            using T = std::remove_cvref_t<decltype(system)>;
            if constexpr (scene_detail::ComponentUpdate<T>) {
                using Query = decltype(scene_detail::stepQuery(&T::updateEach));
                auto step = scene_detail::bindStep(&T::updateEach, dt, [&] { return runtime.input(); });
                records.visit([&](auto& row) { Query::visit(row, step); });
                return {};
            } else if constexpr (requires { system.update(runtime, dt); })
                return detail::invokeChecked([&] { return system.update(runtime, dt); });
            else if constexpr (requires { &T::update; }) return dispatch(&T::update, dt);
            else {
                static_assert(scene_detail::ComponentStart<T> || requires { system.start(runtime); },
                              "Expected startEach, updateEach or a portable system update");
                return {};
            }
        }, std::index_sequence_for<Systems...>{});
    }
    Status update(auto& runtime, float dt) {
        std::nullptr_t empty{};
        return update(runtime, dt, empty);
    }
};

template<class... Systems> struct SystemRegistry {
    using Pipeline = SystemPipeline<Systems...>;
};
}
}
