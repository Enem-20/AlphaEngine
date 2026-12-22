#pragma once

#include <concepts>
#include <tuple>
#include <type_traits>
#include <utility>

namespace Alpha::Engine::Game {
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

template<class System>
consteval int priority() {
    if constexpr (requires { System::order; }) return System::order;
    else return 0;
}

template<class... Systems>
struct SystemOrder {
    static constexpr unsigned count = sizeof...(Systems);
    struct Plan {
        unsigned indices[count + 1]{};
        unsigned size{};
    };
    struct Edges { bool required[count + 1]; };
    template<class T, class... Deps>
    static constexpr bool needs = (std::same_as<T, Deps> || ...);

    template<class... Deps>
    static consteval Edges row(std::type_identity<Uses<Deps...>>) {
        return Edges{needs<Systems, Deps...>...};
    }
    static consteval Plan sort() {
        Plan result{};
        if constexpr (count != 0) {
            constexpr int priorities[]{priority<Systems>()...};
            constexpr Edges graph[]{row(dependencies<Systems>())...};
            bool used[count]{};
            unsigned incoming[count]{};
            for (unsigned i = 0; i < count; ++i)
                for (unsigned j = 0; j < count; ++j)
                    incoming[i] += graph[i].required[j];
            while (result.size < count) {
                unsigned next = count;
                for (unsigned i = 0; i < count; ++i)
                    if (!used[i] && !incoming[i] && (next == count || priorities[i] < priorities[next]))
                        next = i;
                if (next == count) break;
                used[next] = true;
                result.indices[result.size++] = next;
                for (unsigned i = 0; i < count; ++i)
                    incoming[i] -= graph[i].required[next];
            }
        }
        return result;
    }
    static constexpr auto plan = sort();
    static_assert(plan.size == count, "Cycle in scene system dependencies");
    template<template<class...> class Target, std::size_t... I>
    static auto apply(std::index_sequence<I...>) ->
        Target<std::tuple_element_t<plan.indices[I], std::tuple<Systems...>>...>;
};
}
}
