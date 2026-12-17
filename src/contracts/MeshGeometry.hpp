#pragma once

#include <Alpha/Contracts/RenderFrame.hpp>
#include <Alpha/Contracts/Transform.hpp>

namespace Alpha::Engine::detail {

struct MeshAxes { Vec3 x, y, z; };
struct MeshTriangle {
    DrawCommand command;
    float depth;
};
struct MeshUV { float u, v; };

inline DrawCommand::TriangleUV::Texel meshTexel(const Sprite& uv, MeshUV value) {
    auto pixel = [](unsigned origin, unsigned size, float v) {
        const auto offset = v <= 0 ? 0 : v >= 1 ? size : static_cast<unsigned>(v * size + .5f);
        return static_cast<unsigned char>(origin + offset > 255 ? 255 : origin + offset);
    };
    return {pixel(uv.u, uv.w, value.u), pixel(uv.v, uv.h, value.v)};
}

}
