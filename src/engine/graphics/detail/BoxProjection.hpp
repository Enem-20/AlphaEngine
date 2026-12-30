#pragma once

#include <Alpha/Contracts/MeshGeometry.hpp>
#include <Alpha/Engine/FixedMath.hpp>

namespace Alpha::Engine::detail {

// A yaw-only box has four vertical edges. Share a perspective divide between
// each pair of corners. Near/far intersections and large coordinates must
// go through full clipping. The GPU clips the remaining edges at the viewport.
struct BoxProjection {
    struct Vertex {
        DrawCommand::Point pixel;
        int depth;
    };
    Vertex vertices[8];
    static constexpr bool outside(DrawCommand::Point a, DrawCommand::Point b, DrawCommand::Point c) {
        return (a.x < 0 && b.x < 0 && c.x < 0) || (a.x >= 320 && b.x >= 320 && c.x >= 320) ||
               (a.y < 0 && b.y < 0 && c.y < 0) || (a.y >= 240 && b.y >= 240 && c.y >= 240);
    }

    static constexpr bool fits(float value, float bound) {
        return (std::bit_cast<unsigned>(value) & 0x7fffffffu) <= std::bit_cast<unsigned>(bound);
    }

    enum class Result { Outside, Ready, Clip };
    Result project(const Transform& t, Vec3 eye, float focal, float nearPlane, float farPlane) {
        using namespace FixedMath;
        if (!fits(t.position.x, 65536) || !fits(t.position.y, 65536) || !fits(t.position.z, 65536) ||
            !fits(eye.x, 65536) || !fits(eye.y, 65536) || !fits(eye.z, 65536) || !fits(t.scale.x, 32) ||
            !fits(t.scale.z, 32) || !fits(t.scale.y, 32) || !fits(t.rotation.x, 0) || !fits(t.rotation.z, 0) ||
            !fits(t.rotation.y, 1e7f) || std::bit_cast<unsigned>(focal) - 1 >= std::bit_cast<unsigned>(512.f) - 1)
            return Result::Clip;
        const int z = fromFloat<12>(eye.z) - fromFloat<12>(t.position.z);
        const int x = fromFloat<12>(t.position.x) - fromFloat<12>(eye.x);
        const int y = fromFloat<12>(eye.y) - fromFloat<12>(t.position.y);
        const int halfY = fromFloat<11>(t.scale.y);
        const int a = fromFloat<11>(t.scale.x), b = fromFloat<11>(t.scale.z);
        const int minZ = fromFloat<12>(nearPlane), maxZ = fromFloat<12>(farPlane);
        const int span = (a < 0 ? -a : a) + (b < 0 ? -b : b);
        if (z + span < minZ - 8) return Result::Outside;
        if (z - span <= minZ + 8 || z + span >= maxZ - 8 || z < 4096 || z > (256 << 12) || x < -(256 << 12) ||
            x > (256 << 12) || y < -(256 << 12) || y > (256 << 12))
            return Result::Clip;
        int dx = a, dz = 0, ex = 0, ez = b;
        if (!fits(t.rotation.y, 0)) {
            const unsigned phase = phaseFromDegrees(t.rotation.y);
            const int c = cos12(phase), s = sin12(phase);
            dx = (c * a) >> 12;
            dz = (s * a) >> 12;
            ex = (s * b) >> 12;
            ez = (c * b) >> 12;
        }
        const int f = fromFloat<10>(focal);
        unsigned outside = 15;
        for (int i = 0; i < 4; ++i) {
            const int u = x + ((i & 1) ? dx : -dx) + ((i & 2) ? -ex : ex);
            const int depth = z + ((i & 1) ? dz : -dz) + ((i & 2) ? ez : -ez);
            if (depth < 4096) return Result::Clip;
            // Q10 focal length divided by Q12 depth (ratio in Q10).
            const int ratio = int((static_cast<unsigned>(f) << 12) / unsigned(depth));
            auto pixel = [ratio](int amount) {
                return int((static_cast<long long>(amount) * ratio + (1 << 21)) >> 22);
            };
            const int px = 160 + pixel(u);
            const int top = 120 + pixel(y - halfY), bottom = 120 + pixel(y + halfY);
            if (px < -320 || px > 639 || top < -120 || top > 359 || bottom < -120 || bottom > 359) return Result::Clip;
            outside &= unsigned(px < 0) | (unsigned(px >= 320) << 1) | (unsigned(top < 0 && bottom < 0) << 2) |
                       (unsigned(top >= 240 && bottom >= 240) << 3);
            // Store in cube index order. Each vertex participates in up to
            // six triangles, so resolve the edge and Y endpoint just once.
            const unsigned first = (i & 1) | ((i & 2) << 1);
            vertices[first] = {{short(px), short(bottom)}, depth};
            vertices[first ^ 3] = {{short(px), short(top)}, depth};
        }
        return outside ? Result::Outside : Result::Ready;
    }
    DrawCommand::Point corner(unsigned i) const { return vertices[i].pixel; }
    int depth(unsigned i) const { return vertices[i].depth; }
};
} // namespace Alpha::Engine::detail
