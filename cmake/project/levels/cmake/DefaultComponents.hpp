#pragma once

namespace Gameplay::Components {
struct Health {
    int hp{100};
};
struct PlayerInput {
    int player{};
};
struct SceneExit {
    bool enabled{true};
};
struct Velocity {
    float x{}, y{}, z{};
};
struct Spin {
    float x{}, y{60}, z{};
};
}
