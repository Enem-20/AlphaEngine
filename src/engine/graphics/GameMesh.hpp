#pragma once

#include <Alpha/Engine/Drawable.hpp>
#include <Alpha/Engine/FixedMesh.hpp>
#include <Alpha/Engine/MeshRenderer.hpp>
#include <Alpha/Engine/MeshLod.hpp>
#if !ALPHA_PS1 || ALPHA_SCENE_MESH_TINT
#include <Alpha/Engine/MeshTint.hpp>
#endif
#include <Alpha/Engine/GameLimits.hpp>

namespace Alpha::Engine {

template<unsigned Vertices, unsigned Indices>
using GameMesh = FixedMesh<Vertices, Indices>;

#if ALPHA_PS1
using GameMeshRenderer = FixedMeshRenderer<GameLimits::vertices, GameLimits::triangles, true>;
#else
using GameMeshRenderer = FixedMeshRenderer<GameLimits::dynamic ? 0 : GameLimits::vertices,
                                           GameLimits::dynamic ? 0 : GameLimits::triangles>;
#endif

namespace detail {

inline bool isGeometry(const Drawable& drawable) {
    return !drawable.empty() && (drawable.space != "screen" || drawable.shape != "quad" ||
                                 !drawable.model.path.empty() || !drawable.vertices.empty() || !drawable.indices.empty());
}

inline bool hasGeometry(const auto& object) {
    const auto* drawable = object.template getComponent<Drawable>();
    return (drawable && isGeometry(*drawable)) || object.template getComponent<MeshRenderer>();
}

inline Status drawGeometry(GameMeshRenderer& renderer, const auto& object, auto& resources) {
    auto drawModel = [&](const Transform& t, const AssetRef<Model>& ref, bool screen, unsigned tint = 0xffffff) -> Status {
        auto asset = ref.load(resources);
        if (!asset) return fail(asset.error());
        const auto& model = **asset;
        return renderer.draw(t, model.vertices.data(), model.vertices.size(),
                             model.indices.data(), model.indices.size(), tint, false, screen);
    };
    if (auto* mesh = object.template getComponent<MeshRenderer>()) {
        unsigned tint = 0xffffff;
#if !ALPHA_PS1 || ALPHA_SCENE_MESH_TINT
        if (const auto* color = object.template getComponent<MeshTint>()) tint = color->rgb;
#endif
        const auto* model = &mesh->model;
        if (const auto* lod = object.template getComponent<MeshLod>()) {
            if (!lod->valid()) return fail("Invalid MeshLod distances");
            model = &lod->select(mesh->model, object.transform().position, renderer.eye());
        }
        if (auto status = drawModel(object.transform(), *model, false, tint); !status) return status;
    }
    const auto* drawable = object.template getComponent<Drawable>();
    if (!drawable || !isGeometry(*drawable)) return {};
    const auto& d = *drawable;
    const bool screen = d.space == "screen";
    if (!screen && d.space != "world") return fail("Drawable space must be screen or world");
    if (!material_storage::valid(d.vertices) || !material_storage::valid(d.indices))
        return fail("Drawable geometry capacity exceeded");
    const bool custom = !d.vertices.empty() || !d.indices.empty();
    const bool shape = !d.shape.empty(), file = !d.model.path.empty();
    if (shape + file + custom != 1)
        return fail("Drawable expects one geometry source");
    for (auto dim : {d.width, d.height, d.depth})
        if (!(dim > 0 && material_storage::finite(dim))) return fail("Invalid drawable dimensions");
    auto t = object.transform();
    t.scale.x *= d.width;
    t.scale.y *= d.height;
    t.scale.z *= d.depth;
    if (file) return drawModel(t, d.model, screen);
    if (custom) {
        if (d.vertices.size() > ~0u || d.indices.size() > ~0u) return fail("Drawable geometry is too large");
        if (const auto* attrs = object.template getComponent<VertexAttributes>()) {
            if (!material_storage::valid(attrs->channels)) return fail("Too many vertex attribute channels");
            for (const auto& channel : attrs->channels) {
                if (channel.name.empty() || !material_storage::valid(channel.name) ||
                    !channel.width || channel.width > 4 || !material_storage::valid(channel.values) ||
                    channel.values.size() % channel.width || channel.values.size() / channel.width != d.vertices.size())
                    return fail("Inconsistent vertex attribute channel");
            }
        }
        return renderer.draw(t, d.vertices.data(), d.vertices.size(), d.indices.data(), d.indices.size(),
                             0xffffff, false, screen);
    }
    Drawable geometry;
    constexpr unsigned capacity = GameLimits::dynamic ? 1u << 20 : GameLimits::vertices + 3 * GameLimits::triangles;
    auto status = primitives::generate(geometry, d.shape, d.segments, capacity);
    if (!status) return status;
    return renderer.draw(t, geometry.vertices.data(), geometry.vertices.size(),
                         geometry.indices.data(), geometry.indices.size(), 0xffffff, false, screen);
}

}

}
