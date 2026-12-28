#pragma once

#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Engine/Material.hpp>

namespace Alpha::Engine::Levels {

enum class Role;

struct Primitive3D {
    static constexpr auto type = "Alpha.Primitive3D.v1";
    enum class Shape : unsigned { Cube, Pyramid };
    Shape shape{};
    unsigned color{0xffffff};

    constexpr Role role() const;
};

#if !ALPHA_PS1 || ALPHA_SCENE_MULTI_RENDERER
struct PrimitiveMaterial {
    static constexpr auto type = "Alpha.PrimitiveMaterial.v1";
    Material value{};
    Vec3 scale{1, 1, 1};
};
#endif

}
