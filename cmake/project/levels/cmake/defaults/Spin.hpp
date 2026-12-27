#pragma once

namespace Gameplay::Components {
struct Spin {
    static const Spin defaults;
    float x{}, y{defaults.y}, z{};
};
}
