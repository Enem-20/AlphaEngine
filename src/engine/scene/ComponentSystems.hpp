#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/GameInput.hpp>
#include <Alpha/Engine/SystemOrder.hpp>

namespace Alpha::Engine::Game::scene_detail {
// A component hook operates on one matching object. Only the dispatcher
// knows whether the references come from a live scene or a cartridge.
template<class... Refs>
concept ComponentReferences = sizeof...(Refs) != 0 &&
    ((std::is_lvalue_reference_v<Refs> && std::is_class_v<std::remove_cvref_t<Refs>> &&
      !std::same_as<std::remove_cvref_t<Refs>, GameInput> &&
      once<std::remove_cvref_t<Refs>, std::remove_cvref_t<Refs>...>) && ...);

template<class... Refs> requires ComponentReferences<Refs...>
struct ComponentQuery {
    template<class... Components>
    static constexpr bool declared = (once<std::remove_cvref_t<Refs>, Components...> && ...);
    template<class Row>
    static constexpr bool matches = (Row::template contains<std::remove_cvref_t<Refs>> && ...);
    template<class Row>
    static constexpr bool writes = matches<Row> && (!std::is_const_v<std::remove_reference_t<Refs>> || ...);

    template<class Scene, class Host>
    static auto visit(Scene& scene, Host& host, auto fn) {
        return scene.template each<std::remove_cvref_t<Refs>...>(host, [&](unsigned, auto&, auto&... components) {
            fn(components...);
            return Status{};
        });
    }

    template<class Row>
    static constexpr void visit(Row& row, auto fn) {
        if constexpr (matches<Row>)
            fn(row.template get<std::remove_cvref_t<Refs>>()...);
    }
};

template<class... Refs> requires ComponentReferences<Refs...>
ComponentQuery<Refs...> startQuery(void (*)(Refs...));

template<class... Refs> requires ComponentReferences<Refs...>
ComponentQuery<Refs...> stepQuery(void (*)(float, Refs...));

template<class... Refs> requires ComponentReferences<Refs...>
ComponentQuery<Refs...> stepQuery(void (*)(float, GameInput, Refs...));

template<class T> concept ComponentStart = requires { startQuery(&T::startEach); };
template<class T> concept ComponentUpdate = requires { stepQuery(&T::updateEach); };

template<class... Refs>
auto bindStep(void (*fn)(float, Refs...), float dt, auto&&) {
    return [=](auto&... values) { fn(dt, values...); };
}
template<class... Refs>
auto bindStep(void (*fn)(float, GameInput, Refs...), float dt, auto&& readInput) {
    return [=, pad = readInput()](auto&... values) { fn(dt, pad, values...); };
}
}
