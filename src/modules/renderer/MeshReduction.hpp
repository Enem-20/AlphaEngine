#pragma once

#include "Primitives.hpp"
#include "MeshBounds.hpp"
#include <unordered_map>

namespace Alpha::Engine::Render {

// Cluster within position cells, retaining a real source vertex for every
// cluster. A normal sector and UV chart split preserve hard edges and seams.
class MeshReduction {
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
    static constexpr std::size_t minimumIndices = 128*3;
    static unsigned level(float distance, float start) {
        return distance >= start*3 ? 2 : distance >= start ? 1 : 0;
    }

    static MeshData simplify(const Model& src, const MeshBounds& bounds, unsigned level) {
        if (!bounds.valid() || level==0 || src.indices.size()<minimumIndices || src.indices.size()%3 ||
            src.vertices.empty() || src.vertices.size()>UINT32_MAX) return {};
        const auto c = bounds.center(), h = bounds.half();
        const unsigned divisions = level==1 ? 14 : 6;
        auto cell = [&](float x, float center, float extent) {
            const float relative = extent>0 ? ((x-center)/extent+1)*.5f : 0.f;
            return unsigned(std::clamp(relative*divisions,0.f,float(divisions-1)));
        };
        MeshData out;
        std::unordered_map<Cell,unsigned,Hash> grid;
        std::vector<unsigned> indices(src.vertices.size());
        for (unsigned i=0; i<src.vertices.size(); ++i) {
            const auto& v=src.vertices[i];
            if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z)) return {};
            unsigned key = sector(v);
            key = key*divisions + cell(v.x,c.x,h.x);
            key = key*divisions + cell(v.y,c.y,h.y);
            key = key*divisions + cell(v.z,c.z,h.z);
            if (!(std::abs(v.u) < 1.e8f && std::abs(v.v) < 1.e8f)) return {};
            const Cell bin{key, int(std::floor(v.u*4)), int(std::floor(v.v*4))};
            const auto [entry, added] = grid.try_emplace(bin, unsigned(out.vertices.size()));
            if (added) out.vertices.push_back(v);
            indices[i]=entry->second;
        }
        for (std::size_t i=0; i<src.indices.size(); i+=3) {
            const auto* f=src.indices.data()+i;
            if (std::max({f[0],f[1],f[2]}) >= indices.size()) return {};
            const auto a=indices[f[0]], b=indices[f[1]], d=indices[f[2]];
            if (a!=b && b!=d && d!=a) out.indices.insert(out.indices.end(),{a,b,d});
        }
        if (out.indices.size()<3 || out.indices.size()>=src.indices.size()) return {};
        return out;
    }
};
}
