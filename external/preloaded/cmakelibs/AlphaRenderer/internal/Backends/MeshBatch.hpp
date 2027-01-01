#pragma once

#include "RenderTypes.hpp"

namespace Alpha::Engine::Render {

// A snapshot can be shared by several windows and graph passes. Reject only
// when every target misses the bounds. Custom shaders may move vertices.
inline void cullMeshes(Snapshot& scene, float widestAspect) {
    for (auto& shard : scene.shards)
        std::erase_if(shard.quads, [widestAspect](const Quad& quad) {
            return quad.world() && !quad.shader && quad.mesh->minimumAspect > widestAspect;
        });
}

// Only the built-in world shader has the matching instance layout.
inline bool instanceMesh(const Quad& item) noexcept {
    return item.world() && !item.shader;
}

inline bool compatibleMeshInstances(const Quad& a, const Quad& b) noexcept {
    return instanceMesh(a) && instanceMesh(b) &&
           bool(a.mesh->irradiance) == bool(b.mesh->irradiance) &&
           a.mesh->model && a.mesh->model == b.mesh->model &&
           !a.mesh->stream && !b.mesh->stream && a.pass == b.pass &&
           a.renderTexture == b.renderTexture && a.overlayWindow == b.overlayWindow &&
           a.blend == b.blend && a.state == b.state;
}

template<class Image>
bool compatibleMeshes(const Quad& a, const Quad& b, Image first, Image second) noexcept {
    return first == second && a.filter == b.filter && compatibleMeshInstances(a, b);
}

}
