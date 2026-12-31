#pragma once

#include <Alpha/Engine/Drawable.hpp>
#include <Alpha/Engine/Lighting3D.hpp>
#include <Alpha/Engine/Primitive3D.hpp>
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

#if !ALPHA_PS1 || ALPHA_SCENE_LIGHTING_3D
[[nodiscard]] inline Status collectLighting(Lighting3D& lighting, auto&& eachObject,
                                          const RenderInterpolation* poses = nullptr) {
    Status result;
    auto visible = [&](const auto& object) {
        if (!result || !object.active()) return false;
        const auto* layer = object.template getComponent<RenderLayer>();
        return !layer || layer->visible;
    };
    eachObject([&](unsigned, const auto& object) {
        if (!visible(object)) return;
        const auto& pose = detail::displayPose(poses, object, object.transform());
        if (const auto* light = object.template getComponent<Light3D>(); light && !lighting.add(pose, *light))
            result = fail("Invalid 3D light or light capacity exceeded");
        if (const auto* probe = object.template getComponent<ReflectionProbe3D>(); probe && !lighting.add(pose, *probe))
            result = fail("Invalid reflection probe or probe capacity exceeded");
    });
    if (!result || !lighting.castsShadows()) return result;
    eachObject([&](unsigned id, const auto& object) {
        if (!visible(object)) return;
        const auto* surface = object.template getComponent<Surface3D>();
        if (surface && !surface->castShadows) return;
        auto transform = detail::displayPose(poses, object, object.transform());
        if (const auto* d = object.template getComponent<Drawable>(); d && !d->empty() && d->space == "world") {
            transform.scale.x *= d->width;
            transform.scale.y *= d->height;
            transform.scale.z *= d->depth;
        } else if (!object.template getComponent<MeshRenderer>() &&
                   !object.template getComponent<Levels::Primitive3D>()) return;
#if !ALPHA_PS1 || ALPHA_SCENE_MULTI_RENDERER
        else if (const auto* part = object.template getComponent<Levels::PrimitiveMaterial>())
            transform.scale = light3d::mul(transform.scale, part->scale);
#endif
        if (!lighting.occluder(id, transform))
            result = fail("Invalid shadow caster or caster capacity exceeded");
    });
    lighting.prepareShadows();
    return result;
}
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

#if ALPHA_SOFTWARE_PREVIEW_LIGHT && !ALPHA_PS1
template<class Sample>
struct PreviewTints {
    Sample sample;
    unsigned first{};
    unsigned triangleTint(unsigned face) const { return sample(first + face); }

    // Packed material factors are linear. Convert the combined tint to
    // display values with a small gamma-2 table, after material modulation.
    static unsigned display(unsigned color) {
        static constexpr auto table = [] {
            std::array<unsigned char, 256> values{};
            unsigned v = 0;
            for (unsigned i = 0; i < 256; ++i) {
                while (v * (v + 1) < i * 255) ++v;
                values[i] = static_cast<unsigned char>(v);
            }
            return values;
        }();
        return (unsigned(table[(color >> 16) & 255]) << 16) |
               (unsigned(table[(color >> 8) & 255]) << 8) | table[color & 255];
    }
};
#endif

inline Status drawLitMesh(GameMeshRenderer& renderer, const Transform& t,
                          const auto* vertices, unsigned count, const auto* indices, unsigned size,
                          unsigned tint, bool screen, [[maybe_unused]] const Lighting3D::Shade* shade) {
#if !ALPHA_PS1
    if (shade && !screen)
        return renderer.draw(t, vertices, count, indices, size, tint, false, false, *shade);
#if ALPHA_SOFTWARE_PREVIEW_LIGHT
    if (!screen) {
        // A neutral camera light for inspecting models in otherwise unlit scenes.
        // Evaluate only faces surviving clipping and projection, in object space.
        using namespace light3d;
        const auto axes = light3d::axes(t.rotation);
        const auto view = unit(sub(renderer.eye(), t.position));
        const auto light = axes.local(unit(add(view, {-.85f, 1.1f, -.35f})));
        const auto eye = axes.local(view);
        const auto half = unit(add(light, eye));
        const auto scale = t.scale;
        const auto inverse = [](float s) { return std::abs(s) > 1e-8f ? 1.f/s : 0.f; };
        const Vec3 normalScale{inverse(scale.x), inverse(scale.y), inverse(scale.z)};
        auto lit = [&](unsigned face) {
            const auto& a = vertices[indices[3*face]];
            const auto& b = vertices[indices[3*face+1]];
            const auto& c = vertices[indices[3*face+2]];
            Vec3 normal{};
            if constexpr (requires { a.nx; a.ny; a.nz; })
                normal = mul(Vec3{a.nx+b.nx+c.nx, a.ny+b.ny+c.ny, a.nz+b.nz+c.nz}, normalScale);
            if (dot(normal, normal) < 1e-12f) {
                auto edge = [&](const auto& p) { return mul(Vec3{p.x-a.x,p.y-a.y,p.z-a.z}, scale); };
                normal = cross(edge(b), edge(c));
            }
            normal = unit(normal);
            if (dot(normal, eye) < 0) normal = mul(normal, -1.f);
            const auto diffuse = sat(dot(normal, light));
            auto specular = sat(dot(normal, half));
            for (int i = 0; i < 5; ++i) specular *= specular;
            const auto energy = sat(.06f + .77f * diffuse + .6f * specular);
            return modulate(tint, unsigned(energy * 255 + .5f) * 0x010101u);
        };
        return renderer.draw(t, vertices, count, indices, size, tint, false, false, PreviewTints{lit});
    }
#endif
#elif ALPHA_SCENE_LIGHTING_3D
    // A single object sample keeps projection, clipping and ordering on the fixed path.
    if (shade && !screen) tint = shade->tint(tint);
#endif
    return renderer.draw(t, vertices, count, indices, size, tint, false, screen);
}

inline Status drawGeometry(GameMeshRenderer& renderer, const auto& object, auto& resources,
                           [[maybe_unused]] const Lighting3D* lighting = nullptr,
                           const RenderInterpolation* poses = nullptr) {
    const auto& pose = displayPose(poses, object, object.transform());
    auto draw = [&](const Transform& t, const auto* vertices, unsigned count, const auto* indices,
                    unsigned size, unsigned tint, bool screen) -> Status {
#if !ALPHA_PS1 || ALPHA_SCENE_LIGHTING_3D
        if (lighting && !screen) {
            const auto* surface = object.template getComponent<Surface3D>();
            if (surface && !surface->valid()) return fail("Invalid 3D surface");
            if (lighting->active() || (surface && (surface->baked || surface->emissive > 0))) {
                const auto shade = lighting->shade(object.id(), t, renderer.eye(), surface ? *surface : Surface3D{});
                return drawLitMesh(renderer, t, vertices, count, indices, size, tint, screen, &shade);
            }
        }
#endif
        return drawLitMesh(renderer, t, vertices, count, indices, size, tint, screen, nullptr);
    };
    auto drawModel = [&](const Transform& t, const AssetRef<Model>& ref, bool screen, unsigned tint = 0xffffff) -> Status {
        auto asset = ref.load(resources);
        if (!asset) return fail(asset.error());
        const auto& model = **asset;
        return draw(t, model.vertices.data(), model.vertices.size(),
                             model.indices.data(), model.indices.size(), tint, screen);
    };
    if (auto* mesh = object.template getComponent<MeshRenderer>()) {
        unsigned tint = 0xffffff;
#if !ALPHA_PS1 || ALPHA_SCENE_MESH_TINT
        if (const auto* color = object.template getComponent<MeshTint>()) tint = color->rgb;
#endif
        const auto* model = &mesh->model;
#if !ALPHA_PS1 || !ALPHA_PACKED_GAME || ALPHA_SCENE_MESH_LOD
        // Match the generated component registry. A fixed game without
        // MeshLod has no such column, so also omit the projection code.
        if (const auto* lod = object.template getComponent<MeshLod>()) {
            if (!lod->valid()) return fail("Invalid MeshLod distances or bounds");
            model = renderer.lodModel(*lod, mesh->model, pose);
            if constexpr (requires { resources.requestDetail(model->path); }) {
                const auto* fallback = !lod->distant.path.empty() ? &lod->distant :
                                       !lod->medium.path.empty() ? &lod->medium : &mesh->model;
                if (model && model != fallback && !resources.requestDetail(model->path)) model = fallback;
            }
        }
#endif
        if (model) {
            if (auto status = drawModel(pose, *model, false, tint); !status) return status;
        }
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
    auto t = pose;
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
        return draw(t, d.vertices.data(), d.vertices.size(), d.indices.data(), d.indices.size(),
                             0xffffff, screen);
    }
    Drawable geometry;
    constexpr unsigned capacity = GameLimits::dynamic ? 1u << 20 : GameLimits::vertices + 3 * GameLimits::triangles;
    auto status = primitives::generate(geometry, d.shape, d.segments, capacity);
    if (!status) return status;
    return draw(t, geometry.vertices.data(), geometry.vertices.size(),
                         geometry.indices.data(), geometry.indices.size(), 0xffffff, screen);
}

}

}
