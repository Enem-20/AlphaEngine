#pragma once

namespace Gameplay::Components {
struct SceneExit {
    static const SceneExit defaults;
    bool enabled{defaults.enabled};
};
}
