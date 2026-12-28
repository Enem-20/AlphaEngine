#pragma once

namespace Alpha::Engine {
// A nonzero group shares this pose with other renderers in the same scene.
struct Animator {
    static constexpr auto type = "Alpha.Animator.v1";
    char rig[97]{};
    unsigned group{}, clip{};
    bool tree{}, playing{true};
    float speed{1};
    float input0{}, input1{}, input2{}, input3{};
};
}
