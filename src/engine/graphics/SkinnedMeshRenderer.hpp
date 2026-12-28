#pragma once

namespace Alpha::Engine {
// Zero group uses the Animator on the same object. A part is a mesh/material slot in the rig.
struct SkinnedMeshRenderer {
    static constexpr auto type = "Alpha.SkinnedMeshRenderer.v1";
    unsigned group{}, part{};
    char material[128]{};
    bool visible{true};
};
}
