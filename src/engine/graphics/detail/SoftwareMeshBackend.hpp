#pragma once

#include <Alpha/Contracts/MeshGeometry.hpp>
#include <Alpha/Engine/detail/GameBuffer.hpp>
#include <algorithm>

namespace Alpha::Engine::detail {

template<unsigned MaxVertices, unsigned MaxTriangles>
class MeshBackend {
    GameBuffer<Vec3, MaxVertices> vertices_;
    GameBuffer<unsigned, MaxTriangles> order_;

public:
    static bool valid(Vec3 v, float limit = 1e30f) {
        return v.x >= -limit && v.x <= limit && v.y >= -limit && v.y <= limit &&
               v.z >= -limit && v.z <= limit;
    }

    Vec3* positions(unsigned count) {
        return vertices_.ensure(count) ? vertices_.data() : nullptr;
    }

    const unsigned* depthOrder(const MeshTriangle* faces, unsigned count) {
        if (!order_.ensure(count)) return nullptr;
        for (unsigned i = 0; i < count; ++i) {
            unsigned pos = i;
            while (MaxTriangles && pos && faces[order_[pos - 1]].depth < faces[i].depth) {
                order_[pos] = order_[pos - 1];
                --pos;
            }
            order_[pos] = i;
        }
        if constexpr (!MaxTriangles) {
            if (count > 1)
                std::sort(order_.data(), order_.data() + count, [&](unsigned a, unsigned b) {
                    const float da = faces[a].depth, db = faces[b].depth;
                    return da == db ? a < b : da > db;
                });
        }
        return order_.data();
    }
};

}
