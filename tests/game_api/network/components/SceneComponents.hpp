#pragma once

#include <defaults/PlayerInput.hpp>
#include <defaults/SceneExit.hpp>
#include <defaults/Spin.hpp>
#include <defaults/Velocity.hpp>

namespace Gameplay::Components {
struct Health {
    int hp{100}, local{};
};
}
