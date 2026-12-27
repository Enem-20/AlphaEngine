#pragma once

namespace Gameplay::Components {
struct Health {
    static const Health defaults;
    int hp{defaults.hp};
};
}
