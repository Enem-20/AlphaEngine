#pragma once
#include <Alpha/Engine/GameDevice.hpp>
#include <Alpha/Engine/PhysicsFixed.hpp>

namespace Alpha::Engine::MegaDrive {
// Camera-space indexed lines projected onto the 40x28 name table. The caller
// chooses a tile and may erase a previous drawing with the background tile.
class MeshLayer {
    RenderFrame& frame_;
    struct Point { int x, y; };
    static unsigned outside(Point p) {
        return (p.x < 0 ? 1u : p.x >= int(columns) ? 2u : 0u) |
               (p.y < 0 ? 4u : p.y >= int(rows) ? 8u : 0u);
    }
    static bool clip(Point& a, Point& b) {
        for (;;) {
            const auto left = outside(a), right = outside(b);
            if (!(left | right)) return true;
            if (left & right) return false;
            auto& p = left ? a : b;
            const auto code = left ? left : right;
            if (code & 12) {
                const int y = code & 4 ? 0 : int(rows - 1);
                p = {a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y), y};
            } else {
                const int x = code & 1 ? 0 : int(columns - 1);
                p = {x, a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x)};
            }
        }
    }
    bool stamp(Point a, Point b, Word tile) {
        if (!clip(a, b)) return true;
        const int sx = a.x < b.x ? 1 : -1, sy = a.y < b.y ? 1 : -1;
        const int dx = (b.x - a.x) * sx, dy = (a.y - b.y) * sy;
        int error = dx + dy;
        for (;;) {
            if (!frame_.cell(a.x, a.y, tile)) return false;
            if (a.x == b.x && a.y == b.y) return true;
            const int twice = 2 * error;
            if (twice >= dy) { error += dy; a.x += sx; }
            if (twice <= dx) { error += dx; a.y += sy; }
        }
    }
public:
    struct Vertex { Fixed x, y, z; };
    struct Edge { Word a, b; };
    explicit MeshLayer(RenderFrame& frame) : frame_(frame) {}

    [[nodiscard]] Status wireframe(const Vertex* vertices, unsigned count,
                                   const Edge* edges, unsigned size, Word tile) {
        if (!vertices || !edges) return fail("Invalid line mesh");
        for (unsigned i = 0; i < size; ++i)
            if (edges[i].a >= count || edges[i].b >= count) return fail("Invalid mesh index");
        auto project = [](Vertex v) {
            return Point{20 + 20 * v.x.raw() / v.z.raw(), 14 - 20 * v.y.raw() / v.z.raw()};
        };
        for (unsigned i = 0; i < size; ++i) {
            const auto& a = vertices[edges[i].a];
            const auto& b = vertices[edges[i].b];
            if (a.z < Fixed(1) || b.z < Fixed(1)) continue;
            if (!stamp(project(a), project(b), tile)) return fail("Mesh exhausted tile budget");
        }
        return {};
    }
};
}
