#pragma once

#include "MaterialCatalog.hpp"
#include "Materials.hpp"
#include "Meshes.hpp"
#include "QuadGeometry.hpp"
#include <Alpha/Engine/MeshTint.hpp>
#include <Alpha/Engine/Primitive3D.hpp>
#include <cmath>
#include <numbers>

namespace Alpha::Engine::Render {

struct DrawSources {
    const Rectangle* rectangle;
    const MeshRenderer* mesh;
    const Drawable* drawable;
    const Levels::Primitive3D* primitive;

    explicit DrawSources(const auto& object) :
        rectangle(object.template get<Rectangle>()), mesh(object.template get<MeshRenderer>()),
        drawable(object.template get<Drawable>()), primitive(object.template get<Levels::Primitive3D>()) {
        if (drawable && drawable->empty()) drawable = nullptr;
        if (rectangle && !rectangle->a) rectangle = nullptr;
    }
    explicit operator bool() const { return rectangle || mesh || drawable || primitive; }
};

class DrawBindings {
    ComponentReader components_;
    const Material* material_;
    bool resolved_;

public:
    DrawBindings(ComponentReader components, const Material* material)
        : components_(components), material_(material), resolved_(material != nullptr) {}

    Result<const Material*> resolve(const MaterialCatalog& catalog, const ScenePass& pass, const Material* own) {
        if (!pass.material.source.empty() || !pass.material.shader.empty()) return &pass.material;
        if (own) return own;
        if (!resolved_) {
            auto match = catalog.match(components_);
            if (!match) return fail(match.error());
            material_ = *match;
            resolved_ = true;
        }
        return material_;
    }
};

struct SceneDraws {
    std::size_t worker;
    std::vector<Quad>& quads;
    std::span<const ScenePass> passes;
    const MaterialCatalog& catalog;
    Materials& materials;
    Meshes& meshes;

    Status gather(const auto* object, DrawSources sources) const {
        const auto* layer = object->template get<RenderLayer>();
        if (layer && !layer->visible) return {};
        const auto* visibility = object->template get<RenderMask>();
        if (visibility && !visibility->bits) return {};
        const auto* texture = object->template get<RenderTexture>();
        const std::string_view name = layer ? std::string_view(layer->name) : "default";
        const auto& t = *object->transform;
        DrawBindings bindings(object->components, object->template get<Material>());
        auto submit = [&](Quad base, bool world, const Material* own, const VertexAttributes* attributes, auto emit) -> Status {
            if (visibility) base.visibility = visibility->bits;
            for (std::uint32_t slot = 0; slot < passes.size(); ++slot) {
                const auto& pass = passes[slot];
                if (!pass.matches(name, world)) continue;
                auto quad = base;
                quad.pass = slot;
                if (!pass.bind(quad, texture)) continue;
                auto chosen = bindings.resolve(catalog, pass, own);
                if (!chosen) return fail(chosen.error());
                const auto index = quads.size();
                if (*chosen) {
                    auto status = materials.apply(worker, index, quad, **chosen, object->components, attributes);
                    if (!status) return status;
                }
                quads.push_back(quad);
                if (auto status = emit(index, *chosen); !status) return status;
            }
            return {};
        };
        const auto* attributes = sources.mesh || sources.drawable || sources.primitive
            ? object->template get<VertexAttributes>() : nullptr;
        auto solid = [&](unsigned rgb) {
            return Quad{.id = object->id,
                        .color = {(rgb >> 16 & 255) / 255.f, (rgb >> 8 & 255) / 255.f, (rgb & 255) / 255.f, 1},
                        .blend = MaterialBlend::Opaque};
        };
        if (sources.mesh) {
            const auto* tint = object->template get<MeshTint>();
            const auto reader = object->components;
            const auto* lod = reader.find ? static_cast<const MeshLod*>(reader.find(reader.context, MeshLod::type).instance) : nullptr;
            if (lod && !lod->valid()) return fail("Invalid MeshLod distances");
            auto status = submit(solid(tint ? tint->rgb : 0xffffff), true, nullptr, attributes, [&](auto i, const Material* m) -> Status {
                const bool program = m && (!m->source.empty() || !m->shader.empty() || !m->variants.empty());
                meshes.add(worker, i, *sources.mesh, t, lod, program);
                return {};
            });
            if (!status) return status;
        }
        if (const auto* shape = sources.primitive) {
            const auto* separate = object->template get<Levels::PrimitiveMaterial>();
            auto model = t;
            if (separate) {
                model.scale.x *= separate->scale.x;
                model.scale.y *= separate->scale.y;
                model.scale.z *= separate->scale.z;
            }
            const auto* key = shape->shape == Levels::Primitive3D::Shape::Cube ? "cube" : "pyramid";
            auto status = submit(solid(shape->color), true, separate ? &separate->value : nullptr, attributes, [&](auto i, auto) -> Status {
                meshes.primitive(worker, i, key, model);
                return {};
            });
            if (!status) return status;
        }
        if (sources.drawable) {
            const bool world = sources.drawable->space == "world";
            auto quad = solid(0xffffff);
            if (!world) quad.blend = MaterialBlend::Alpha;
            auto status = submit(quad, world, nullptr, attributes, [&](auto i, auto) {
                return meshes.add(worker, i, object->id, *sources.drawable, t);
            });
            if (!status) return status;
        }
        const auto* rect = sources.rectangle;
        if (!rect) return {};
        const float w = rect->width * t.scale.x * 0.5f;
        const float h = rect->height * t.scale.y * 0.5f;
        const float angle = t.rotation.z * (std::numbers::pi_v<float> / 180.f);
        if (!std::isfinite(t.position.z) || !std::isfinite(t.position.x) || !std::isfinite(t.position.y) ||
            !std::isfinite(w) || !std::isfinite(h) || !std::isfinite(angle)) return {};
        const float x = t.position.x, y = t.position.y;
        const auto xy = angle == 0.f
            ? std::array{x-w, y-h, x+w, y-h, x+w, y+h, x-w, y+h}
            : quadCorners(x, y, w, h, std::cos(angle), std::sin(angle));
        Quad quad{t.position.z, object->id, xy,
            {rect->r / 255.f, rect->g / 255.f, rect->b / 255.f, rect->a / 255.f}};
        return submit(quad, false, nullptr, nullptr, [](auto, auto) -> Status { return {}; });
    }
};
}
