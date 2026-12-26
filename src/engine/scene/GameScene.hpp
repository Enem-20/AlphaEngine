#pragma once

#include <Alpha/Engine/FixedScene.hpp>
#include <Alpha/Engine/GameLimits.hpp>

namespace Alpha::Engine {

namespace detail {
template<unsigned Limit, bool Grow = GameLimits::dynamic, class... Deferred>
using GameScenePolicy = ScenePolicy<Limit, Grow, 1u << 20, Deferred...>;
}

template<unsigned Limit, class... Components>
using SceneStorage = BasicScene<detail::GameScenePolicy<Limit>, Components...>;

template<class... Components>
using GameScene = SceneStorage<GameLimits::objects, Components...>;

}
