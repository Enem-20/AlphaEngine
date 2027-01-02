#pragma once
#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/ProjectScene.hpp>

namespace Alpha::Engine::MegaDrive::project {
// Resolve read/write access from the very same query signature as the live
// scene. An object used only during baking or read by const reference stays
// in ROM. The compiler erases slots which don't require RAM.
template<const auto& Initial, class Schedule, class Scene = std::remove_cvref_t<decltype(Initial)>>
class Session;

template<const auto& Initial, class... S, class... Rows>
class Session<Initial, Plan<S...>, Records<Rows...>> {
    using Schedule = Plan<S...>;
    template<class T> struct InRom {};
    template<class Row>
    static consteval auto slot() {
        if constexpr (Schedule::template writable<Row>) return std::get<Row>(Initial.objects);
        else return InRom<Row>{};
    }
    template<class T> static constexpr bool baked = queries::ComponentStart<T> && !queries::ComponentUpdate<T> &&
        !requires { &T::start; } && !requires { &T::update; };
    static constexpr bool runtime = !(baked<S> && ...);
    [[no_unique_address]] std::conditional_t<runtime, Game::SystemPipeline<S...>, InRom<Schedule>> systems_{};
    [[no_unique_address]] std::tuple<decltype(slot<Rows>())...> rows_{slot<Rows>()...};
public:
    template<class Row> constexpr auto& row() {
        if constexpr (Schedule::template writable<Row>) return std::get<Row>(rows_);
        else return std::get<Row>(Initial.objects);
    }
    template<unsigned Id> constexpr auto& object() {
        return row<std::remove_cvref_t<decltype(Initial.template object<Id>())>>();
    }
    constexpr void visit(auto fn) { (fn(row<Rows>()), ...); }

    Status start(auto& host) {
        if constexpr (runtime) return systems_.start(host);
        return {};
    }
    Status update(auto& host, float dt) {
        if constexpr (runtime) return systems_.update(host, dt, *this);
        return {};
    }
};
}
