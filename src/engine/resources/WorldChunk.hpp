#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/NavMesh.hpp>
#include <bit>
#include <span>

namespace Alpha::Engine {

// Non-owning, little-endian representation of a streamed grid. It need not be
// aligned. A record stores a walkable cell, not six vertices and six edges.
class WorldChunk {
    WorldChunk() = default;
    std::span<const unsigned char> bytes_;
    unsigned word(unsigned offset) const {
        const auto* p = bytes_.data() + offset;
        return unsigned(p[0]) | unsigned(p[1]) << 8 | unsigned(p[2]) << 16 | unsigned(p[3]) << 24;
    }
    float number(unsigned offset) const { return std::bit_cast<float>(word(offset)); }
    unsigned key(unsigned i) const { return word(headerBytes + 4 * objectCount() + 8 * i); }
    float elevation(unsigned i) const { return number(headerBytes + 4 * objectCount() + 8 * i + 4); }
    unsigned edge(unsigned i, int dx, int dz, unsigned half) const {
        const unsigned n = side();
        const int x = int(key(i) % n) + dx, z = int(key(i) / n) + dz;
        if (unsigned(x) >= n || unsigned(z) >= n) return Physics::NavTriangle::none;
        const unsigned wanted = unsigned(z) * n + unsigned(x);
        unsigned lo = 0, hi = cellCount();
        while (lo < hi) {
            const auto mid = (lo + hi) / 2;
            if (key(mid) < wanted)
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo == cellCount() || key(lo) != wanted || std::abs(elevation(lo) - elevation(i)) > step())
            return Physics::NavTriangle::none;
        return 2 * lo + half;
    }

  public:
    static constexpr unsigned magic = 0x31435741u, headerBytes = 36;
    static Result<WorldChunk> open(std::span<const unsigned char> bytes) {
        if (bytes.size() < headerBytes) return fail("Truncated world chunk");
        WorldChunk chunk;
        chunk.bytes_ = bytes;
        const auto n = chunk.side();
        if (chunk.word(0) != magic || !n || n > 256 || !std::isfinite(chunk.pitch()) ||
            !(chunk.pitch() >= .01f && chunk.pitch() <= 10000.f) || !std::isfinite(chunk.step()) || chunk.step() < 0 ||
            chunk.step() > 10000 || chunk.cellCount() > n * n ||
            chunk.objectCount() > (bytes.size() - headerBytes) / 4 ||
            bytes.size() - headerBytes - 4 * chunk.objectCount() != 8 * chunk.cellCount())
            return fail("Invalid world chunk dimensions");
        for (unsigned i = 0; i < chunk.objectCount(); ++i)
            if (!chunk.object(i) || chunk.object(i) > 0x7fffffff || (i && chunk.object(i) <= chunk.object(i - 1)))
                return fail("Invalid world object ID");
        for (unsigned i = 0; i < chunk.cellCount(); ++i)
            if (chunk.key(i) >= n * n || !std::isfinite(chunk.elevation(i)) || (i && chunk.key(i) <= chunk.key(i - 1)))
                return fail("Invalid world navigation cell");
        return chunk;
    }
    int x() const { return std::bit_cast<int>(word(4)); }
    int z() const { return std::bit_cast<int>(word(8)); }
    unsigned side() const { return word(12); }
    float pitch() const { return number(16); }
    float step() const { return number(20); }
    unsigned objectCount() const { return word(24); }
    unsigned cellCount() const { return word(28); }
    unsigned region() const { return word(32); }
    unsigned object(unsigned local) const { return local < objectCount() ? word(headerBytes + 4 * local) : 0; }
    unsigned triangleCount() const { return 2 * cellCount(); }
    Physics::NavTriangle triangle(unsigned local) const {
        if (local >= triangleCount()) return {};
        const unsigned i = local / 2;
        const float u = float(x()) * side() + key(i) % side(), v = float(z()) * side() + key(i) / side();
        const auto p = pitch(), y = elevation(i);
        const Vec3 a{u * p, y, v * p}, b{(u + 1) * p, y, v * p}, c{u * p, y, (v + 1) * p}, d{b.x, y, c.z};
        if (local % 2) return {{b, d, c}, {edge(i, 1, 0, 0), edge(i, 0, 1, 0), local - 1}};
        return {{a, b, c}, {edge(i, 0, -1, 1), local + 1, edge(i, -1, 0, 1)}};
    }
    bool unpack(std::span<Physics::NavTriangle> output) const {
        if (output.size() < triangleCount()) return false;
        for (unsigned i = 0; i < triangleCount(); ++i) output[i] = triangle(i);
        return true;
    }
};
} // namespace Alpha::Engine
