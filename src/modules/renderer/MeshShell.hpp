#pragma once

#include "RenderTypes.hpp"
#include <bit>

namespace Alpha::Engine::Render {

// A bounding box is not generally opaque. Certify only meshes whose actual
// indexed triangles cover every face, including duplicated vertices at UV seams.
enum class MeshShell { None, Rectangle, Box };

inline MeshShell meshShell(const Model& model, Vec3 center, Vec3 half) {
    const bool rectangle = model.indices.size() == 6 && half.z == 0;
    if (!(half.x > 0 && half.y > 0) ||
        (!rectangle && !(model.indices.size() == 36 && half.z > 0))) return MeshShell::None;
    const auto corner = [&](unsigned index) {
        if (index >= model.vertices.size()) return 8u;
        const auto& point = model.vertices[index];
        unsigned bits = 0;
        auto axis = [&](float x, float c, float h, unsigned bit) {
            if (double(x) == double(c) - h) return true;
            if (double(x) != double(c) + h) return false;
            bits |= bit;
            return true;
        };
        // Require exact agreement with the projected hull. An approximate
        // match could bridge narrow cracks between separate wall pieces.
        return axis(point.x, center.x, half.x, 1) && axis(point.y, center.y, half.y, 2) &&
               axis(point.z, center.z, half.z, 4) ? bits : 8u;
    };
    unsigned faces[6]{};
    for (unsigned i = 0; i < model.indices.size(); i += 3) {
        const unsigned a = corner(model.indices[i]), b = corner(model.indices[i+1]),
                       c = corner(model.indices[i+2]);
        if ((a|b|c) >= 8 || a == b || b == c || a == c) return MeshShell::None;
        const unsigned varying = (a ^ b) | (b ^ c);
        if (std::popcount(varying) != 2) return MeshShell::None;
        const auto fixed = 7u ^ varying;
        auto& face = faces[2 * std::countr_zero(fixed) + int((a & fixed) != 0)];
        const unsigned triangle = (1u << a) | (1u << b) | (1u << c);
        if (!face) {
            face = triangle;
            continue;
        }
        // Distinct triangles must share a diagonal, not an outside edge.
        const auto shared = face & triangle;
        if (std::popcount(shared) != 2 ||
            unsigned(std::countr_zero(shared) ^ std::countr_zero(shared & (shared-1))) != varying)
            return MeshShell::None;
        face |= triangle;
    }
    if (rectangle) return MeshShell::Rectangle;
    for (auto face : faces) if (std::popcount(face) != 4) return MeshShell::None;
    return MeshShell::Box;
}

}
