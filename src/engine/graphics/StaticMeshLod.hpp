#pragma once

#include <Alpha/Contracts/ModelVertex.hpp>
#include <Alpha/Contracts/Transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace Alpha::Engine {

// Shared by the asset compiler and the renderer. Spans describe one immutable
// mesh in local space. The path depends on geometry, not the project's names.
class StaticMeshLod {
    std::span<const ModelVertex> vertices;
    std::span<const std::uint32_t> indices;

    static unsigned sector(const ModelVertex& v) {
        const float x=std::abs(v.nx), y=std::abs(v.ny), z=std::abs(v.nz);
        if (x >= y && x >= z) return v.nx < 0 ? 0 : 1;
        if (y >= z) return v.ny < 0 ? 2 : 3;
        return v.nz < 0 ? 4 : 5;
    }
    struct Cell {
        unsigned position;
        int u, v;
        bool operator==(const Cell&) const = default;
    };
    struct Hash {
        std::size_t operator()(Cell cell) const noexcept {
            return cell.position ^ unsigned(cell.u)*0x9e3779b9u ^ unsigned(cell.v)*0x85ebca6bu;
        }
    };

public:
    static constexpr unsigned importedLevels = 3;
    static constexpr std::size_t minimumIndices = 128*3;
    struct Extents {
        Vec3 center{}, half{};
        bool valid{};
    };

    StaticMeshLod(std::span<const ModelVertex> points, std::span<const std::uint32_t> elements)
        : vertices(points), indices(elements) {}

    static unsigned level(float distance, float start) {
        return distance >= start*3 ? 2 : distance >= start ? 1 : 0;
    }

    static Extents bounds(std::span<const ModelVertex> points) {
        if (points.empty()) return {};
        constexpr float inf = std::numeric_limits<float>::infinity();
        std::array<float, 3> low{inf,inf,inf}, high{-inf,-inf,-inf};
        for (const auto& v : points) {
            const std::array p{v.x, v.y, v.z};
            for (unsigned i = 0; i < 3; ++i) {
                if (!std::isfinite(p[i])) return {};
                low[i] = std::min(low[i], p[i]);
                high[i] = std::max(high[i], p[i]);
            }
        }
        auto center = [&](unsigned i) { return low[i]*.5f + high[i]*.5f; };
        auto half = [&](unsigned i) { return high[i]*.5f - low[i]*.5f; };
        return {{center(0), center(1), center(2)}, {half(0), half(1), half(2)}, true};
    }

    // Bump the directory version for changes to chart grouping or simplification.
    // Hash the AMO1 words in independent lanes so large models can be keyed
    // during loading without one long chain of dependent multiplications.
    std::string prefix() const {
        constexpr std::uint64_t prime = 1099511628211ull;
        std::array<std::uint64_t,4> lanes{vertices.size(),indices.size(),1,2};
        auto absorb = [&](std::span<const std::byte> bytes) {
            using Block = std::array<std::uint32_t,4>;
            auto mix = [&](const Block& words) {
                for (unsigned i=0; i<4; ++i) lanes[i] = (lanes[i]^words[i])*prime;
            };
            while (bytes.size()>=sizeof(Block)) {
                Block words;
                std::memcpy(words.data(),bytes.data(),sizeof(words));
                mix(words);
                bytes=bytes.subspan(sizeof(words));
            }
            if (!bytes.empty()) {
                Block words{};
                std::memcpy(words.data(),bytes.data(),bytes.size());
                mix(words);
            }
        };
        absorb(std::as_bytes(vertices));
        absorb(std::as_bytes(indices));
        std::uint64_t hash = 14695981039346656037ull;
        for (auto lane : lanes) hash=(hash^lane)*prime;
        return "lod/v1/"+std::to_string(hash);
    }
    static std::string path(const std::string& prefix, unsigned level) {
        return prefix+"_"+std::to_string(level)+".amesh";
    }

    // Retain actual source vertices. Normal sectors and UV chart bins preserve
    // hard edges and seams. An empty result means keep the finer model.
    template<class Buffer>
    Buffer simplify(const Extents& bounds, unsigned level) const {
        if (!level || level>importedLevels || indices.size()<minimumIndices) return Buffer{};
        return cluster<Buffer>(bounds,level==1 ? 14 : level==2 ? 6 : 3, [](unsigned){ return 0u; }, [](auto&,unsigned){});
    }

    // A skinned mesh separates moving regions and keeps the corresponding
    // vertex influences. Static meshes use a single region and no extra stream.
    template<class Buffer>
    Buffer cluster(const Extents& bounds, unsigned divisions, auto region, auto retain) const {
        if (!bounds.valid || !divisions || divisions>64 || indices.size()%3 ||
            vertices.empty() || vertices.size()>UINT32_MAX) return Buffer{};
        const auto c = bounds.center, h = bounds.half;
        auto cell = [&](float x, float center, float extent) {
            const float relative = extent>0 ? ((x-center)/extent+1)*.5f : 0.f;
            return unsigned(std::clamp(relative*divisions,0.f,float(divisions-1)));
        };
        Buffer out;
        std::unordered_map<Cell,unsigned,Hash> grid;
        std::vector<unsigned> remap(vertices.size());
        for (unsigned i=0; i<vertices.size(); ++i) {
            const auto& v=vertices[i];
            if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) return Buffer{};
            unsigned key = region(i)*6 + sector(v);
            key = key*divisions + cell(v.x,c.x,h.x);
            key = key*divisions + cell(v.y,c.y,h.y);
            key = key*divisions + cell(v.z,c.z,h.z);
            if (!(std::abs(v.u) < 1.e8f && std::abs(v.v) < 1.e8f)) return Buffer{};
            const Cell bin{key, int(std::floor(v.u*4)), int(std::floor(v.v*4))};
            const auto [entry, added] = grid.try_emplace(bin, unsigned(out.vertices.size()));
            if (added) {
                out.vertices.push_back(v);
                retain(out,i);
            }
            remap[i]=entry->second;
        }
        for (std::size_t i=0; i<indices.size(); i+=3) {
            const auto* f=indices.data()+i;
            if (std::max({f[0],f[1],f[2]}) >= remap.size()) return Buffer{};
            const auto a=remap[f[0]], b=remap[f[1]], d=remap[f[2]];
            if (a!=b && b!=d && d!=a) out.indices.insert(out.indices.end(),{a,b,d});
        }
        if (out.indices.size()<3 || out.indices.size()>=indices.size()) return Buffer{};
        if constexpr (requires { out.remap=std::move(remap); }) out.remap=std::move(remap);
        return out;
    }
};
}
