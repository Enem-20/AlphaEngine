#pragma once

#include <concepts>
#include <tuple>
#include <type_traits>
#include <utility>

namespace Alpha::Engine::Game {
enum class Phase : int {
    Input = 0,
    Simulation = 1024,
    Physics = 2048,
    Animation = 3072,
    Camera = 4096,
    Rendering = 5120
};

template<Phase First, Phase Last>
consteval Phase between() {
    constexpr long long first = static_cast<int>(First), last = static_cast<int>(Last);
    static_assert(last - first > 1, "No space between scene phases");
    return static_cast<Phase>(first + (last - first) / 2);
}

namespace scene_detail {
template<class T, class... All>
inline constexpr bool once = (0u + ... + unsigned(std::same_as<T, All>)) == 1;

template<class System>
consteval Phase phaseOf() {
    if constexpr (requires { System::phase; }) return System::phase;
    else return Phase::Simulation;
}

template<class System>
consteval int priority() {
    if constexpr (requires { System::order; }) return System::order;
    else return 0;
}

template<class... Systems>
struct SystemOrder {
    struct Plan {
        unsigned indices[sizeof...(Systems) + 1]{};
    };
    static consteval Plan sort() {
        Plan result{};
        constexpr Phase phases[]{phaseOf<Systems>()..., Phase::Simulation};
        constexpr int priorities[]{priority<Systems>()..., 0};
        for (unsigned i = 0; i < sizeof...(Systems); ++i) {
            unsigned j = i;
            while (j) {
                const unsigned previous = result.indices[j - 1];
                if (phases[previous] < phases[i] ||
                    (phases[previous] == phases[i] && priorities[previous] <= priorities[i]))
                    break;
                result.indices[j--] = previous;
            }
            result.indices[j] = i;
        }
        return result;
    }
    static constexpr auto plan = sort();
    template<template<class...> class Target, std::size_t... I>
    static auto apply(std::index_sequence<I...>) ->
        Target<std::tuple_element_t<plan.indices[I], std::tuple<Systems...>>...>;
};
}
}
