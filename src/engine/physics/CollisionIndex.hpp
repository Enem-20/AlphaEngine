#pragma once

#include <Alpha/Contracts/Asset.hpp>
#include <Alpha/Engine/SpatialIndex.hpp>
#include <bit>
#include <cstdint>
#include <float.h>

namespace Alpha::Engine::Physics {
namespace narrow {
// Reject whole faces in mesh space before scaling vertices or computing a
// normal. The moving interval encloses the complete sweep, including end caps.
class SweepAxis {
#if ALPHA_PS1
    // Both signs of zero must touch the same boundary on the R3000.
    static unsigned key(float x) {
        const unsigned bits = std::bit_cast<unsigned>(x);
        return bits >> 31 ? 0u - bits : bits + 0x80000000u;
    }
#else
    static float key(float x) { return x; }
#endif
    decltype(key(0.f)) lo_, hi_;

  public:
    SweepAxis(float mid, float motion, float radius, float scale) {
        const float extent = radius + .5f * std::abs(motion);
        // A collapsed dimension cannot safely be used to reject a triangle.
        float low = -FLT_MAX, high = FLT_MAX;
        if (scale != 0) {
            const float a = (mid - extent) / scale, b = (mid + extent) / scale;
            if (std::isfinite(a) && std::isfinite(b)) {
                const float pad = 4 * FLT_EPSILON * (1 + std::abs(a) + std::abs(b));
                low = std::min(a, b) - pad;
                high = std::max(a, b) + pad;
            }
        }
        lo_ = key(low);
        hi_ = key(high);
    }
    bool outside(float x, float y, float z) const {
        const auto a = key(x), b = key(y), c = key(z);
        return (a < lo_ && b < lo_ && c < lo_) || (a > hi_ && b > hi_ && c > hi_);
    }
    bool before(float high) const { return key(high) < lo_; }
    bool after(float low) const { return key(low) > hi_; }
#if !ALPHA_PS1
    float low() const { return lo_; }
    float high() const { return hi_; }
#endif
};

inline Vec3 position(const ModelVertex& v) { return {v.x, v.y, v.z}; }

inline SpatialBounds faceRange(const Model& model, unsigned begin, unsigned end) {
    auto p = position(model.vertices[model.indices[begin]]);
    SpatialBounds box{p, p};
    for (unsigned i = begin + 1; i < end; ++i) {
        p = position(model.vertices[model.indices[i]]);
        box.include({p, p});
    }
    return box;
}

// Fine Terrain tiles store two triangles per cell, sorted by row then
// column. Painted layers may omit any cell. Use the existing vertices as
// height samples so no additional height map or per-cell storage is needed.
struct HeightField {
    static bool matches(const Model& m) {
        if (m.indices.size() % 6) return false;
        float row{}, bottom{}, right{};
        for (unsigned i = 0; i < m.indices.size(); i += 6) {
            const auto* q = m.indices.data() + i;
            if (q[1] != q[4] || q[2] != q[3]) return false;
            const auto& a = m.vertices[q[0]];
            const auto& c = m.vertices[q[1]];
            const auto& b = m.vertices[q[2]];
            const auto& d = m.vertices[q[5]];
            if (!(a.x < b.x && a.z < c.z && a.x == c.x && a.z == b.z && b.x == d.x && c.z == d.z))
                return false;
            if (i && (row == a.z ? (bottom != c.z || right > a.x) : bottom > a.z)) return false;
            row = a.z;
            bottom = c.z;
            right = b.x;
        }
        return true;
    }

    static void query(const Model& m, SweepAxis x, SweepAxis z, auto visit) {
        auto corner = [&](unsigned cell, unsigned k) -> const ModelVertex& {
            return m.vertices[m.indices[cell * 6 + k]];
        };
        // Binary search both dimensions using the exact baked coordinates.
        auto lower = [](unsigned first, unsigned end, auto before) {
            while (first < end) {
                const unsigned mid = first + (end - first) / 2;
                if (before(mid)) first = mid + 1;
                else end = mid;
            }
            return first;
        };
        const unsigned cells = unsigned(m.indices.size() / 6);
        unsigned row = lower(0, cells, [&](unsigned i) { return z.before(corner(i, 5).z); });
        while (row < cells && !z.after(corner(row, 0).z)) {
            const float start = corner(row, 0).z;
            const auto end = lower(row + 1, cells, [&](unsigned i) { return corner(i, 0).z == start; });
            auto i = lower(row, end, [&](unsigned j) { return x.before(corner(j, 5).x); });
            for (; i < end && !x.after(corner(i, 0).x); ++i) visit(i * 6, i * 6 + 6);
            row = end;
        }
    }
};

class FaceTree {
#if ALPHA_PS1
    // Two levels below the mesh bounds. Halves and quarters of the original
    // face order avoid a per-triangle permutation and a recursive build.
    SpatialBounds nodes_[6];
    static unsigned offset(unsigned i, unsigned count) { return (count / 3 * i / 4) * 3; }
#else
    static constexpr unsigned group = 12; // Four consecutive faces per BVH item.
    DynamicSpatialStorage storage_;
#endif

  public:
    bool build(const Model& m) {
        const auto size = unsigned(m.indices.size());
#if ALPHA_PS1
        for (unsigned i = 0; i < 4; ++i) nodes_[2 + i] = faceRange(m, offset(i, size), offset(i + 1, size));
        for (unsigned i = 0; i < 2; ++i) {
            nodes_[i] = nodes_[2 + i * 2];
            nodes_[i].include(nodes_[3 + i * 2]);
        }
        return true;
#else
        const auto count = (size - 1) / group + 1;
        return storage_.resizeStatic(count) && SpatialIndex(storage_).build(count, [&](unsigned i) {
            const unsigned start = group * i;
            return SpatialItem{faceRange(m, start, start + std::min(group, size - start)), start};
        });
#endif
    }

    void query(unsigned size, SweepAxis x, SweepAxis y, SweepAxis z, auto visit) const {
#if ALPHA_PS1
        auto overlaps = [&](const SpatialBounds& b) {
            return !(x.before(b.max.x) || x.after(b.min.x) || y.before(b.max.y) || y.after(b.min.y) ||
                     z.before(b.max.z) || z.after(b.min.z));
        };
        for (unsigned i = 0; i < 2; ++i)
            if (overlaps(nodes_[i]))
                for (unsigned k = 2 * i; k < 2 * i + 2; ++k)
                    if (overlaps(nodes_[2 + k])) visit(offset(k, size), offset(k + 1, size));
#else
        const SpatialBounds area{{x.low(), y.low(), z.low()}, {x.high(), y.high(), z.high()}};
        storage_.view().query(area, [&](unsigned start) { visit(start, start + std::min(group, size - start)); });
#endif
    }
};
} // namespace narrow

// Holds only local bounds and indices. The current mesh data always comes
// from a live immutable asset lease. Moving a collider needs no rebuild.
class CollisionIndex {
    friend class CollisionGeometry;
    enum class Kind : unsigned char { Empty, Linear, Grid, Tree };
    Kind kind_{};
    std::uintptr_t identity_{};
    unsigned long long version_{};
    SpatialBounds box_{};
    narrow::FaceTree tree_;

    void prepare(const Asset<Model>& asset) {
        const auto key = reinterpret_cast<std::uintptr_t>(asset.get());
        if (version_ && version_ == asset.version() && identity_ == key) return;
        rebuild(asset, key);
    }

    [[gnu::cold]] void rebuild(const Asset<Model>& asset, std::uintptr_t key) {
        version_ = 0;
        kind_ = Kind::Empty;
        const auto& m = *asset;
        if (m.vertices.size() < 3 || m.indices.size() < 3 || m.indices.size() % 3 || m.indices.size() > ~0u) return;
        const auto p = narrow::position(m.vertices.front());
        box_ = {p, p};
        for (const auto& v : m.vertices) {
            const auto point = narrow::position(v);
            if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) return;
            box_.include({point, point});
        }
        for (auto i : m.indices)
            if (i >= m.vertices.size()) return;
        kind_ = Kind::Linear;
        if (m.indices.size() >= 48) {
            if (narrow::HeightField::matches(m)) kind_ = Kind::Grid;
            else if (tree_.build(m)) kind_ = Kind::Tree;
        }
        identity_ = key;
        version_ = asset.version();
    }

    void query(const Model& m, narrow::SweepAxis x, narrow::SweepAxis y, narrow::SweepAxis z, auto visit) const {
        if (kind_ == Kind::Empty || x.before(box_.max.x) || x.after(box_.min.x) || z.before(box_.max.z) ||
            z.after(box_.min.z) || y.before(box_.max.y) || y.after(box_.min.y)) return;
        if (kind_ == Kind::Grid) return narrow::HeightField::query(m, x, z, visit);
        const auto size = unsigned(m.indices.size());
        if (kind_ == Kind::Tree) return tree_.query(size, x, y, z, visit);
        visit(0u, size);
    }

  public:
    void clear() { version_ = 0; kind_ = Kind::Empty; }
    bool heightField() const { return kind_ == Kind::Grid; }
    bool hierarchy() const { return kind_ == Kind::Tree; }
};
} // namespace Alpha::Engine::Physics
