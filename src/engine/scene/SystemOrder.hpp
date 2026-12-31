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

// Optional ordering for systems in the same phase and priority.
template<class... Systems> struct After {};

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

// Existing projects may have unrelated nested aliases called After.
template<class T> inline constexpr bool isAfter = false;
template<class... T> inline constexpr bool isAfter<After<T...>> = sizeof...(T) != 0;
template<class S>
concept HasDependencies = requires { typename S::After; } && isAfter<typename S::After>;

template<class S, class T>
consteval bool waitsFor() {
    if constexpr (HasDependencies<S>)
        return []<class... Dependencies>(After<Dependencies...>) {
            return (std::same_as<T, Dependencies> || ...);
        }(typename S::After{});
    else return false;
}

template<class... Systems>
struct SystemOrder {
    struct Plan {
        unsigned indices[sizeof...(Systems) + 1]{};
        bool valid{true};
    };
    struct Edges {
        bool needs[sizeof...(Systems) + 1]{};
        bool valid{true};
    };
    template<class S>
    static consteval Edges edges() {
        if constexpr (HasDependencies<S>) {
            return []<class... Dependencies>(After<Dependencies...>) {
                return Edges{{waitsFor<S, Systems>()...}, (once<Dependencies, Systems...> && ...)};
            }(typename S::After{});
        } else return {};
    }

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
        if constexpr ((HasDependencies<Systems> || ...)) {
            constexpr Edges graph[]{edges<Systems>()...};
            constexpr auto count = sizeof...(Systems);
            unsigned remaining[count]{};
            for (unsigned i = 0; i < count; ++i) {
                if (!graph[i].valid) result.valid = false;
                for (unsigned j = 0; j < count; ++j) remaining[i] += graph[i].needs[j];
            }
            // Stable topological order within a priority. A later phase or
            // priority cannot be promoted to satisfy a conflicting edge.
            for (unsigned i = 0; i < count; ++i) {
                const auto first = result.indices[i];
                auto j = i;
                while (j < count && remaining[result.indices[j]]) ++j;
                const auto selected = result.indices[j];
                if (j == count || phases[selected] != phases[first] || priorities[selected] != priorities[first]) {
                    result.valid = false;
                    break;
                }
                for (; j > i; --j) result.indices[j] = result.indices[j - 1];
                result.indices[i] = selected;
                for (unsigned k = 0; k < count; ++k) remaining[k] -= graph[k].needs[selected];
            }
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
