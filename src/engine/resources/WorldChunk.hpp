#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/NavMesh.hpp>
#include <bit>
#include <span>

namespace Alpha::Engine {

// Heights at one XZ coordinate are sorted top to bottom. Use the same
// tie-break at bake time and in a resident chunk, including on chunk seams.
namespace Navigation {
inline unsigned nearest(unsigned begin, unsigned end, float height, auto elevation) {
    auto lo = begin, hi = end;
    while (lo < hi) {
        const unsigned mid = (lo + hi) / 2;
        if (elevation(mid) > height)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo > begin && (lo == end || height - elevation(lo) >= elevation(lo - 1) - height)) --lo;
    return lo;
}
} // namespace Navigation

// Non-owning, little-endian representation of a streamed grid. It need not be
// aligned. A record stores a walkable cell, not six vertices and six edges.
class WorldChunk {
    template<class, class, unsigned, class, bool, bool, unsigned> friend class SceneWorld;
    WorldChunk() = default;
    std::span<const unsigned char> bytes_;
    unsigned word(unsigned offset) const {
        const auto* p = bytes_.data() + offset;
        return unsigned(p[0]) | unsigned(p[1]) << 8 | unsigned(p[2]) << 16 | unsigned(p[3]) << 24;
    }
    float number(unsigned offset) const { return std::bit_cast<float>(word(offset)); }
    unsigned key(unsigned i) const { return word(headerBytes + 4 * objectCount() + 8 * i); }
    float elevation(unsigned i) const { return number(headerBytes + 4 * objectCount() + 8 * i + 4); }
    static constexpr unsigned none = Physics::NavTriangle::none;
    unsigned lower(unsigned wanted) const {
        unsigned lo = 0, hi = cellCount();
        while (lo < hi) {
            const auto mid = (lo + hi) / 2;
            if (key(mid) < wanted)
                lo = mid + 1;
            else
                hi = mid;
        }
        return lo;
    }
    unsigned nearest(unsigned wanted, float height) const {
        const unsigned lo = lower(wanted);
        if (lo == cellCount() || key(lo) != wanted) return none;
        if (word(0) == magic || lo + 1 == cellCount() || key(lo + 1) != wanted) return lo;
        return Navigation::nearest(lo, lower(wanted + 1), height, [&](unsigned j) { return elevation(j); });
    }
    unsigned link(unsigned i, const WorldChunk& other, unsigned wanted, unsigned half) const {
        const auto h = elevation(i);
        const auto j = other.nearest(wanted, h);
        if (j == none || std::abs(other.elevation(j) - h) > step()) return none;
        // A drop must have a matching upward portal. Never connect two floors to one edge.
        if (word(0) == layeredMagic && nearest(key(i), other.elevation(j)) != i) return none;
        return 2 * j + half;
    }
    unsigned edge(unsigned i, int dx, int dz, unsigned half) const {
        const unsigned n = side();
        const int x = int(key(i) % n) + dx, z = int(key(i) / n) + dz;
        if (unsigned(x) >= n || unsigned(z) >= n) return none;
        return link(i, *this, unsigned(z) * n + unsigned(x), half);
    }

  public:
    static constexpr unsigned magic = 0x31435741u, layeredMagic = 0x32435741u, headerBytes = 36;
    static Result<WorldChunk> open(std::span<const unsigned char> bytes) {
        if (bytes.size() < headerBytes) return fail("Truncated world chunk");
        WorldChunk chunk;
        chunk.bytes_ = bytes;
        const auto n = chunk.side();
        const bool layered = chunk.word(0) == layeredMagic;
        if ((!layered && chunk.word(0) != magic) || !n || n > 256 || !std::isfinite(chunk.pitch()) ||
            !(chunk.pitch() >= .01f && chunk.pitch() <= 10000.f) || !std::isfinite(chunk.step()) || chunk.step() < 0 ||
            chunk.step() > 10000 || chunk.cellCount() > (layered ? 262144u : n * n) ||
            chunk.objectCount() > (bytes.size() - headerBytes) / 4 ||
            bytes.size() - headerBytes - 4 * chunk.objectCount() != 8 * chunk.cellCount())
            return fail("Invalid world chunk dimensions");
        for (unsigned i = 0; i < chunk.objectCount(); ++i)
            if (!chunk.object(i) || chunk.object(i) > 0x7fffffff || (i && chunk.object(i) <= chunk.object(i - 1)))
                return fail("Invalid world object ID");
        for (unsigned i = 0; i < chunk.cellCount(); ++i)
            if (chunk.key(i) >= n * n || !std::isfinite(chunk.elevation(i)) ||
                (i &&
                 (chunk.key(i) < chunk.key(i - 1) ||
                  (chunk.key(i) == chunk.key(i - 1) && (!layered || chunk.elevation(i) >= chunk.elevation(i - 1))))))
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
        for (unsigned i = 0; i < triangleCount(); ++i)
            output[i] = triangle(i);
        return true;
    }
    // Caller owns both the resident chunk views and the triangle workspace.
    // Validate the entire set before writing into a previously usable mesh.
    static bool stitch(std::span<const WorldChunk> chunks, std::span<Physics::NavTriangle> output) {
        unsigned built{};
        return assemble<false>(chunks, output, {}, built);
    }

    // Cache only identifiers and offsets. No pointers survive eviction. Bind
    // this storage to one immutable world revision and one output buffer.
    // Clear a record to force that region to be generated from fresh bytes.
    struct Resident {
        unsigned region{}, first{}, count{};
        int x{}, z{};
    };
    static bool refresh(std::span<WorldChunk> chunks, std::span<Physics::NavTriangle> output,
                        std::span<Resident> cache, unsigned& built) {
        if (cache.size() < chunks.size()) return false;
        return assemble<true>(chunks, output, cache, built);
    }

  private:
    template<bool Reuse>
    static bool assemble(std::span<std::conditional_t<Reuse, WorldChunk, const WorldChunk>> chunks,
                         std::span<Physics::NavTriangle> output, std::span<Resident> cache, unsigned& built) {
        unsigned total = 0;
        for (const auto& c : chunks) {
            if (c.pitch() != chunks.front().pitch() || c.step() != chunks.front().step() ||
                c.side() != chunks.front().side() || c.triangleCount() > output.size() - total ||
                c.triangleCount() > none - total)
                return false;
            for (const auto& prev : chunks) {
                if (&prev == &c) break;
                if (prev.x() == c.x() && prev.z() == c.z()) return false;
            }
            total += c.triangleCount();
        }
        built = 0;
        unsigned retained{};
        if constexpr (Reuse) {
            // Keep survivors in their old order, then append newly resident
            // chunks. In-place compaction only moves towards lower offsets.
            unsigned previousEnd{};
            for (const auto& old : cache) {
                if (!old.count || old.first < previousEnd || old.first > output.size() ||
                    old.count > output.size() - old.first) continue;
                for (unsigned i = retained; i < chunks.size(); ++i) {
                    const auto& c = chunks[i];
                    if (old.region != c.region() || old.x != c.x() || old.z != c.z() ||
                        old.count != c.triangleCount()) continue;
                    previousEnd = old.first + old.count;
                    std::swap(chunks[retained], chunks[i]);
                    cache[retained++] = old;
                    break;
                }
            }
            for (auto& record : cache.subspan(retained)) record = {};
        }
        unsigned base = 0, slot = 0;
        for (const auto& c : chunks) {
            unsigned source = none;
            if constexpr (Reuse) {
                if (slot < retained) source = cache[slot].first;
                cache[slot++] = {c.region(), base, c.triangleCount(), c.x(), c.z()};
            }
            if (source == none) built += c.triangleCount();
            const auto n = c.side();
            struct Neighbor {
                const WorldChunk* chunk{};
                unsigned base{};
            };
            Neighbor west, east, north, south;
            unsigned offset = 0;
            for (const auto& other : chunks) {
                const auto dx = static_cast<long long>(other.x()) - c.x();
                const auto dz = static_cast<long long>(other.z()) - c.z();
                if (!dz && dx == -1) west = {&other, offset};
                if (!dz && dx == 1) east = {&other, offset};
                if (!dx && dz == -1) north = {&other, offset};
                if (!dx && dz == 1) south = {&other, offset};
                offset += other.triangleCount();
            }
            for (unsigned i = 0; i < c.cellCount(); ++i) {
                auto& a = output[base + 2 * i];
                auto& b = output[base + 2 * i + 1];
                if (source == none) {
                    a = c.triangle(2 * i);
                    b = c.triangle(2 * i + 1);
                    for (auto* t : {&a, &b})
                        for (auto& edge : t->adjacent)
                            if (edge != none) edge += base;
                } else if (source != base) {
                    a = output[source + 2 * i];
                    b = output[source + 2 * i + 1];
                    for (auto* t : {&a, &b})
                        for (auto& edge : t->adjacent)
                            if (edge != none) edge = base + (edge - source);
                }
                const auto key = c.key(i);
                auto bridge = [&](Neighbor adjacent, unsigned wanted, unsigned half, unsigned& edge) {
                    if (!adjacent.chunk) {
                        edge = none;
                        return;
                    }
                    const auto local = c.link(i, *adjacent.chunk, wanted, half);
                    if (local != none) edge = adjacent.base + local;
                };
                if (key % n == 0) bridge(west, key + n - 1, 1, a.adjacent[2]);
                if (key % n == n - 1) bridge(east, key - (n - 1), 0, b.adjacent[0]);
                if (key / n == 0) bridge(north, key + n * (n - 1), 1, a.adjacent[0]);
                if (key / n == n - 1) bridge(south, key - n * (n - 1), 0, b.adjacent[1]);
            }
            base += c.triangleCount();
        }
        return true;
    }
};
} // namespace Alpha::Engine
