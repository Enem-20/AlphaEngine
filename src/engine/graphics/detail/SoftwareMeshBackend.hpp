#pragma once

#include <Alpha/Contracts/MeshGeometry.hpp>
#include <Alpha/Engine/detail/GameBuffer.hpp>
#include <algorithm>
#include <bit>
#include <limits>

namespace Alpha::Engine::detail {

template<unsigned MaxVertices, unsigned MaxTriangles>
class MeshBackend {
    GameBuffer<Vec3, MaxVertices> vertices_;
    GameBuffer<unsigned, MaxTriangles> order_;

    const unsigned* radixOrder(const MeshTriangle* faces, unsigned count) {
        auto* src = order_.data();
        auto* dst = src + count;
        auto key = [](float depth) {
            auto bits = std::bit_cast<std::uint32_t>(depth == 0 ? 0.f : depth);
            return bits & 0x80000000u ? bits : bits ^ 0x7fffffffu;
        };
        unsigned offsets[3][2048]{};
        for (unsigned i = 0; i < count; ++i) {
            auto depth = key(faces[i].depth);
            ++offsets[0][depth & 2047];
            ++offsets[1][(depth >> 11) & 2047];
            ++offsets[2][depth >> 22];
        }
        for (unsigned pass = 0; pass < 3; ++pass) {
            unsigned sum = 0;
            for (auto& offset : offsets[pass]) {
                auto begin = sum;
                sum += offset;
                offset = begin;
            }
            for (unsigned i = 0; i < count; ++i) {
                auto index = pass ? src[i] : i;
                auto digit = (key(faces[index].depth) >> (pass * 11)) & 2047;
                dst[offsets[pass][digit]++] = index;
            }
            std::swap(src,dst);
        }
        return src;
    }
public:
    static bool valid(Vec3 v, float limit = 1e30f) {
        return v.x >= -limit && v.x <= limit && v.y >= -limit && v.y <= limit &&
               v.z >= -limit && v.z <= limit;
    }

    Vec3* positions(unsigned count) {
        return vertices_.ensure(count) ? vertices_.data() : nullptr;
    }

    const unsigned* depthOrder(const MeshTriangle* faces, unsigned count) {
        if constexpr (!MaxTriangles && std::numeric_limits<float>::is_iec559) {
            if (count >= 4096 && count <= ~0u / 2 && order_.ensure(count * 2))
                return radixOrder(faces, count);
        }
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
