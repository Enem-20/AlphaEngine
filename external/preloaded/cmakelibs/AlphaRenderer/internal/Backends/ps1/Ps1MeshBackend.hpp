#pragma once

#include <Alpha/Contracts/MeshGeometry.hpp>
#include <Alpha/Contracts/ModelVertex.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <bit>
#include <new>
#include <type_traits>

namespace Alpha::Engine::detail {

struct MeshProjection {
    Vec3 x, y, z, p, scale;
    unsigned width, height;
    float nearPlane, farPlane;
};
struct ProjectedVertex {
    short x, y;
    unsigned depth;
    DrawCommand::Point point() const noexcept { return {x, y}; }
};
bool projectMesh(const MeshProjection&, const Vec3*, unsigned, ProjectedVertex*);
bool projectMesh(const MeshProjection&, const ModelVertex*, unsigned, ProjectedVertex*);

template<unsigned MaxVertices, unsigned MaxTriangles>
class MeshBackend {
    struct CachedView {
        Vec3 position, rotation;
        MeshAxes axes;
        Vec3 origin;
        bool screen, valid;
    } cached_{};

    struct Position {
        float x, y, z;
        operator Vec3() const { return {x, y, z}; }
    };
    struct Projected {
        ProjectedVertex vertices[MaxVertices];
        DrawCommand::TriangleUV::Texel texels[MaxVertices];
        unsigned char ready[MaxVertices];
    };
    struct Positions { Position vertices[MaxVertices]; };
    union {
        Positions positions_;
        Projected projected_;
    };
    using IndexType = std::conditional_t<(MaxTriangles <= 65535), std::uint16_t, unsigned>;
    IndexType order_[MaxTriangles], scratch_[MaxTriangles];

public:
    static bool valid(Vec3 v, float limit = 1e30f) {
        const auto magnitude = [](float f) { return std::bit_cast<unsigned>(f) & 0x7fffffffu; };
        const auto bound = magnitude(limit);
        return magnitude(v.x) <= bound && magnitude(v.y) <= bound && magnitude(v.z) <= bound;
    }

    void begin() { cached_.valid = false; }

    void transform(const Transform& t, bool screen, MeshAxes& basis, Vec3& p, auto compute) {
        auto equal = [](Vec3 a, Vec3 b) {
            return std::bit_cast<unsigned>(a.x) == std::bit_cast<unsigned>(b.x) &&
                   std::bit_cast<unsigned>(a.y) == std::bit_cast<unsigned>(b.y) &&
                   std::bit_cast<unsigned>(a.z) == std::bit_cast<unsigned>(b.z);
        };
        if (cached_.valid && cached_.screen == screen && equal(t.rotation, cached_.rotation) &&
            equal(t.position, cached_.position)) {
            basis = cached_.axes;
            p = cached_.origin;
            return;
        }
        compute();
        cached_ = {t.position, t.rotation, basis, p, screen, true};
    }

    template<class Vertex>
        requires (std::is_same_v<Vertex, Vec3> || std::is_same_v<Vertex, ModelVertex>)
    bool project(const MeshProjection& lens, const Vertex* vertices, unsigned count) {
        auto* projected = ::new (&projected_) Projected;
        return projectMesh(lens, vertices, count, projected->vertices);
    }

    Position* positions(unsigned) {
        return (::new (&positions_) Positions)->vertices;
    }

    template<class Vertex, class Index>
    Status emit(const Vertex* vertices, unsigned vertexCount, const Index* indices, unsigned indexCount,
                const Sprite& uv, DrawSurface surface, unsigned tint, bool cullBack,
                MeshTriangle* faces, unsigned& count) {
        constexpr bool hasUV = requires { vertices[0].u; vertices[0].v; };
        DrawCommand::TriangleUV mapping{};
        if (uv.w) {
            if constexpr (hasUV) {
                __builtin_memset(projected_.ready, 0, vertexCount);
            } else {
                mapping = {{meshTexel(uv, {0,0}), meshTexel(uv, {1,0}), meshTexel(uv, {1,1})}, true};
            }
        }
        const auto& v = projected_.vertices;
        for (unsigned i = 0; i < indexCount; i += 3) {
            const unsigned ia = indices[i], ib = indices[i+1], ic = indices[i+2];
            if (ia >= vertexCount || ib >= vertexCount || ic >= vertexCount ||
                ia == ib || ib == ic || ic == ia) return fail("Invalid mesh index");
            if constexpr (hasUV) {
                if (uv.w) {
                    for (unsigned j = 0; j < 3; ++j) {
                        const unsigned k = indices[i+j];
                        if (!projected_.ready[k]) {
                            const MeshUV coord{vertices[k].u, vertices[k].v};
                            if (!valid({coord.u, coord.v, 0})) return fail("Invalid mesh UV");
                            projected_.texels[k] = meshTexel(uv, coord);
                            projected_.ready[k] = 1;
                        }
                        mapping.corners[j] = projected_.texels[k];
                    }
                    mapping.mapped = true;
                }
            }
            const auto& a = v[ia];
            const auto& b = v[ib];
            const auto& c = v[ic];
            const int area = (b.x-a.x)*(c.y-a.y) - (b.y-a.y)*(c.x-a.x);
            if (!area || (cullBack && area > 0)) continue;
            if (count >= MaxTriangles) return fail("Mesh triangle capacity exceeded");
            auto& face = faces[count++];
            auto& cmd = face.command;
            cmd.points[0] = a.point();
            cmd.points[1] = b.point();
            cmd.points[2] = cmd.points[3] = c.point();
            cmd.color = tint;
            cmd.u = uv.u;
            cmd.v = uv.v;
            cmd.w = uv.w;
            cmd.h = uv.h;
            cmd.surface = surface;
            cmd.mapping = mapping;
            const unsigned sum = a.depth + b.depth + c.depth;
            // GTE depths are Q12 in [8192, 32767], so the sum has 15 to 17 significant bits.
            const unsigned top = sum < 32768 ? 14 : sum < 65536 ? 15 : 16;
            face.depth = std::bit_cast<float>(((126u + top - 12) << 23) + (sum << (23 - top)));
        }
        return {};
    }

    IndexType* depthOrder(const MeshTriangle* faces, unsigned count) {
        // Clipping guarantees positive depth, so IEEE 754 bit patterns preserve depth order.
        auto key = [&](unsigned i) { return std::bit_cast<unsigned>(faces[i].depth); };
        unsigned varying = 0;
        bool sorted = true;
        unsigned previous = ~0u;
        for (unsigned i = 0; i < count; ++i) {
            order_[i] = i;
            const auto depth = key(i);
            if (i) varying |= previous ^ depth;
            sorted &= previous >= depth;
            previous = depth;
        }
        auto* src = order_;
        auto* dst = scratch_;
        if (sorted) return src;
        if (count < 32) {
            for (unsigned i = 1; i < count; ++i) {
                unsigned pos = i;
                while (pos && key(src[pos - 1]) < key(i)) {
                    src[pos] = src[pos - 1];
                    --pos;
                }
                src[pos] = i;
            }
            return src;
        }
        // Dense small batches spend more time scanning empty buckets than
        // sorting. Keep full key precision, but bound each pass to 7 bits.
        constexpr unsigned radix = 128;
        while (varying) {
            const unsigned shift = std::countr_zero(varying);
            varying &= ~((radix-1) << shift);
            IndexType offsets[radix]{};
            auto digit = [&](unsigned i) { return (key(i) >> shift) & (radix-1); };
            for (unsigned i = 0; i < count; ++i) ++offsets[digit(i)];
            unsigned position = 0;
            for (unsigned j = radix; j--;) {
                const auto n = offsets[j];
                offsets[j] = position;
                position += n;
            }
            for (unsigned i = 0; i < count; ++i) {
                const auto index = src[i];
                dst[offsets[digit(index)]++] = index;
            }
            auto* temp = src;
            src = dst;
            dst = temp;
        }
        return src;
    }
};

}
