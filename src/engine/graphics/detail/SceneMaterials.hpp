#pragma once
#if !ALPHA_PS1
#include <Alpha/Engine/RenderQuality.hpp>
#endif

#include <Alpha/Engine/Drawable.hpp>
#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/detail/RectangleCache.hpp>
#include <Alpha/Engine/GameMesh.hpp>
#include <Alpha/Engine/GameMaterials.hpp>
#include <Alpha/Engine/Material.hpp>
#include <concepts>

namespace Alpha::Engine::detail {

class SceneAtlas {
#if ALPHA_PS1
    RectangleCache* cache_;
#endif
    GameFrame& frame_;
    const char* path_{};
    unsigned short page_{};
    unsigned tint_{0xffffff};

    [[nodiscard]] Status bind(const char* source, auto& storage) {
        return GameMaterials::resolve(source, [&]<class T>(const char* path) -> Status {
            if (path_ == path) return {};
            auto asset = storage.template load<T>(path);
            if (!asset) return fail(asset.error());
            auto index = frame_.bind((*asset)->texture());
            if (!index) return fail(index.error());
            path_ = path;
            page_ = *index;
            tint_ = (*asset)->tint();
            return {};
        });
    }

    static bool crop(unsigned origin, unsigned extent, float offset, float scale,
                     unsigned char& start, unsigned short& size) {
        if (!(offset >= 0 && scale > 0 && offset + scale <= 1)) return false;
        const unsigned first = origin + unsigned(offset * extent + .5f);
        const unsigned last = origin + unsigned((offset + scale) * extent + .5f);
        if (last > 256 || first >= last) return false;
        start = static_cast<unsigned char>(first);
        size = static_cast<unsigned short>(last - first);
        return true;
    }

    struct Paint {
        Sprite uv;
        DrawSurface surface;
        unsigned tint = 0xffffff;
        bool visible = true;
        bool styled = false;
    };

    [[nodiscard]] Status compose(Paint& paint, const auto& object, auto& storage,
                                 const Material& m, const Material* base, const Sprite* sprite) {
        auto valid = [](float c) { return c >= 0 && c <= 1; };
        auto color = [&](const Material& part) {
            return valid(part.r) && valid(part.g) && valid(part.b) && valid(part.a);
        };
        if (!color(m) || (base && !color(*base))) return fail("Invalid material color");
        const float alpha = m.a * (base ? base->a : 1.f);
        const auto& blend = base && m.blend.empty() ? base->blend : m.blend;
#if ALPHA_PS1
        paint.visible = alpha >= .5f;
        paint.surface.blend = blend == "additive";
#else
        paint.visible = alpha > 0;
        const auto& filter = base && m.filter.empty() ? base->filter : m.filter;
        auto styled = [](const Material& mat) {
            return !mat.shader.empty() || !mat.components.empty() || !mat.variants.empty() ||
                   !mat.parameters.empty() || bool(mat.state);
        };
        if (alpha != 1 || !blend.empty() || filter == "linear" || styled(m) || (base && styled(*base))) {
            Material style;
            style.a = alpha;
            style.blend = blend;
            style.filter = filter;
            style.shader = base && m.shader.empty() ? base->shader : m.shader;
            style.components = base && m.components.empty() ? base->components : m.components;
            style.variants = base && m.variants.empty() ? base->variants : m.variants;
            style.state = base && !m.state ? base->state : m.state;
            if (base) style.parameters = base->parameters;
            for (const auto& p : m.parameters) {
                auto previous = std::ranges::find(style.parameters, p.name, &MaterialParameter::name);
                if (previous != style.parameters.end()) *previous = p;
                else style.parameters.push_back(p);
            }
            paint.surface.material = frame_.style(static_cast<Material&&>(style));
            paint.surface.components = object.components();
        }
#endif
        if (!paint.visible) return {};
        const auto& path = !m.texture.empty() ? m.texture : base ? base->texture : m.source;
        if (!path.empty()) {
            if (auto status = bind(path.c_str(), storage); !status) return status;
            paint.surface.page = page_;
            paint.tint = tint_;
        }
        auto& uv = paint.uv;
        if (sprite || !path.empty()) {
            const auto* page = frame_.texture(paint.surface.page);
            if (!page || !page->valid()) return fail("Missing texture page");
            const float u = base ? base->offsetU + m.offsetU * base->scaleU : m.offsetU;
            const float v = base ? base->offsetV + m.offsetV * base->scaleV : m.offsetV;
            const float du = base ? m.scaleU * base->scaleU : m.scaleU;
            const float dv = base ? m.scaleV * base->scaleV : m.scaleV;
            if (!crop(uv.u, sprite ? sprite->w : page->width, u, du, uv.u, uv.w) ||
                !crop(uv.v, sprite ? sprite->h : page->height, v, dv, uv.v, uv.h))
                return fail("Material UV region exceeds the texture page");
        }
        auto byte = [](float c) { return unsigned(c * 255 + .5f); };
        paint.tint = modulate(paint.tint, (byte(m.r * (base ? base->r : 1.f)) << 16) |
                                          (byte(m.g * (base ? base->g : 1.f)) << 8) |
                                           byte(m.b * (base ? base->b : 1.f)));
        return {};
    }

public:
    bool cachedRectangle(const auto& object, const Rectangle*& out) const noexcept {
#if ALPHA_PS1
        if constexpr (requires { object.slot(); })
            return cache_ && cache_->lookup(object, out);
#endif
        return false;
    }

    explicit SceneAtlas(GameFrame& frame, [[maybe_unused]] RectangleCache* cache = nullptr) noexcept :
#if ALPHA_PS1
        cache_(cache),
#endif
        frame_(frame) {}

    [[nodiscard]] Status select(Paint& paint, const auto& object, auto& storage, const Sprite* sprite) {
        if (sprite) {
            if (!sprite->w || !sprite->h) return fail("Invalid sprite size");
            paint.uv = *sprite;
        }
        auto selected = object.material();
        if (!selected) return fail(selected.error());
        if (!*selected) {
            auto match = GameMaterials::match([&](const char* name) { return object.hasComponent(name); });
            if (!match) return fail(match.error());
            if (!*match) return {};
            paint.styled = true;
            auto asset = storage.template load<Material>(*match);
            if (!asset) return fail(asset.error());
            return compose(paint, object, storage, **asset, nullptr, sprite);
        }
        paint.styled = true;
        const auto& m = **selected;
        if (!m.valid()) return fail("Invalid material or storage exhausted");
        if (m.source.empty() || GameMaterials::isTexture(m.source.c_str()))
            return compose(paint, object, storage, m, nullptr, sprite);
        auto base = storage.template load<Material>(m.source.c_str());
        if (!base) return fail(base.error());
        return compose(paint, object, storage, m, base->get(), sprite);
    }

    [[nodiscard]] Status mesh(auto& storage, const auto& object, auto& renderer, auto&& draw, unsigned tint = 0xffffff) {
        if (auto* layer = object.template getComponent<RenderLayer>(); layer && !layer->visible) return {};
        Paint paint;
        if (auto status = select(paint, object, storage, nullptr); !status) return status;
        if (!paint.visible) return {};
        renderer.setSurface(paint.surface, paint.uv, tint == 0xffffff ? paint.tint : modulate(paint.tint, tint));
        auto status = draw();
        renderer.setSurface({}, {}, 0xffffff);
        return status;
    }

    [[nodiscard]] Status paint(auto& storage, const auto& object, const Transform& transform,
                               const Rectangle* rectangle, const Sprite* sprite, const Drawable* drawable) {
        const auto* layer = object.template getComponent<RenderLayer>();
        if (layer && !layer->visible) return {};
#if ALPHA_PS1
        const bool plain = rectangle && !layer && !sprite && !drawable &&
            !object.template getComponent<Drawable>() && !object.template getComponent<MeshRenderer>();
#endif
        if (drawable && drawable->empty()) drawable = nullptr;
        if (drawable && (!(drawable->space == "screen") || !(drawable->shape == "quad")))
            return fail("Packed drawable requires a screen-space quad");
        Paint paint;
        if (auto status = select(paint, object, storage, sprite); !status) return status;
        if (!paint.visible) return {};
#if ALPHA_PS1
        if constexpr (requires { object.slot(); })
            if (cache_ && plain && !paint.styled) cache_->markPlain(object.slot());
#endif
        if (rectangle && rectangle->a) {
            const unsigned color = (rectangle->r << 16) | (rectangle->g << 8) | rectangle->b;
            if (!frame_.drawQuad(transform, rectangle->width, rectangle->height, modulate(color, paint.tint),
                                 sprite || drawable ? Sprite{} : paint.uv, paint.surface))
                return fail("Invalid rectangle or full render queue");
        }
        if (drawable || sprite) {
            const float width = drawable ? drawable->width : sprite->w * sprite->scale;
            const float height = drawable ? drawable->height : sprite->h * sprite->scale;
            if (!frame_.drawQuad(transform, width, height, modulate(paint.uv.tint, paint.tint), paint.uv, paint.surface))
                return fail("Invalid quad, sprite or full render queue");
        }
        return {};
    }
};

#if !ALPHA_PS1
inline bool hasSceneDraws(const auto& scene) noexcept {
    if constexpr (requires { scene.template has<Rectangle>(); }) {
        return scene.template has<Rectangle>() || scene.template has<Sprite>() ||
               scene.template has<Drawable>() || scene.template has<MeshRenderer>() ||
               scene.template has<Levels::Primitive3D>() || scene.template has<Camera3D>() ||
               scene.template has<Light3D>() || scene.template has<ReflectionProbe3D>() ||
               scene.template has<GraphicsProfile>() || scene.template has<RenderQuality>();
    }
    return true;
}
#endif

template<class Scene, class Storage>
[[nodiscard]] Status renderScene(Scene& scene, GameFrame& frame, Storage& storage,
                                 GameMeshRenderer* meshes = nullptr, unsigned width = 0, unsigned height = 0,
                                 [[maybe_unused]] bool nativeGeometry = false, RectangleCache* cache = nullptr) {
    const auto* poses = frameInterpolation(frame);
#if ALPHA_PS1
    if constexpr (requires { scene.membershipRevision(); }) {
        if (cache) cache->sync(scene.membershipRevision());
    } else cache = nullptr;
    const auto& objects = scene;
#if ALPHA_SCENE_VIEW_COMPONENTS
    const FixedCamera camera{scene, poses};
#endif
#else
    auto& objects = scene;
#endif
    SceneAtlas atlas(frame, cache);
    return frame.batch([&]() -> Status {
        if (meshes) {
            auto project = [&](auto paint) {
#if ALPHA_PS1 && ALPHA_SCENE_VIEW_COMPONENTS
                return meshes->processView(scene, frame, width, height, .1f, 4096.f, paint, camera);
#else
                return meshes->process(scene, frame, width, height, .1f, 4096.f, paint);
#endif
            };
            const Lighting3D* lighting = nullptr;
#if !ALPHA_PS1 || ALPHA_SCENE_LIGHTING_3D
            Lighting3D lights;
            auto hasLights = [&] {
                if constexpr (requires { scene.template has<Light3D>(); })
                    return scene.template has<Light3D>() || scene.template has<ReflectionProbe3D>();
                else return true;
            };
            if (hasLights()) {
                auto status = collectLighting(lights, [&](auto visit) {
                    scene.eachObject([&](const auto& object) {
#if ALPHA_PS1 && ALPHA_SCENE_VIEW_COMPONENTS
                        if (!camera.visible(object)) return;
#endif
                        visit(object.id(), object);
                    });
                }, poses);
                if (!status) return status;
            }
            lighting = &lights;
#endif
            auto custom = [&](const auto& object, std::invocable auto&& draw) -> Status {
                unsigned tint = 0xffffff;
                const auto& pose = displayPose(poses, object, object.transform());
#if !ALPHA_PS1 || ALPHA_SCENE_LIGHTING_3D
                const auto* surface = object.template getComponent<Surface3D>();
                if (surface && !surface->valid()) return fail("Invalid 3D surface");
                if (lights.active() || (surface && (surface->baked || surface->emissive > 0)))
                    tint = lights.shade(object.id(), pose, meshes->eye(),
                                        surface ? *surface : Surface3D{}).tint(tint);
#endif
                return atlas.mesh(storage, object, *meshes, [&] {
                    if constexpr (requires { draw(&pose); }) return draw(&pose);
                    else return draw();
                }, tint);
            };
            auto all = [&](const auto& object, auto&& draw) {
                if constexpr (std::is_same_v<std::remove_reference_t<decltype(draw)>, std::nullptr_t>)
                    return atlas.mesh(storage, object, *meshes,
                        [&] { return drawGeometry(*meshes, object, storage, lighting, poses); });
                else return custom(object, draw);
            };
#if ALPHA_PS1
            auto status = project(all);
#else
            auto status = nativeGeometry ? project(custom) : project(all);
#endif
            if (!status) return status;
        }
#if !ALPHA_PS1
        if (!hasSceneDraws(objects)) return {};
#endif
        return FrameEncoder::encode(objects, frame, [&](auto& object, const Transform& transform,
                                                      const Rectangle* rectangle, const Sprite* sprite) -> Status {
            const auto* drawable = object.template getComponent<Drawable>();
#if !ALPHA_PS1
            if (nativeGeometry && (hasGeometry(object) || (!sprite && rectangle) ||
                                   object.template getComponent<Levels::Primitive3D>() ||
                                   object.template getComponent<Camera3D>() ||
                                   object.template getComponent<Light3D>() ||
                                   object.template getComponent<ReflectionProbe3D>() ||
                                   object.template getComponent<RenderQuality>() ||
                                   object.template getComponent<GraphicsProfile>() || object.template getComponent<RenderLayer>())) {
                if (auto status = frame.submitObject(object); !status) return status;
                if (!sprite) return {};
                drawable = nullptr;
                rectangle = nullptr;
            }
#endif
            if (!meshes && !nativeGeometry && hasGeometry(object)) return fail("Scene geometry requires a mesh renderer");
            if (drawable && isGeometry(*drawable)) drawable = nullptr;
            if (!drawable && !rectangle && !sprite) {
#if ALPHA_PS1
                if constexpr (requires { object.slot(); })
                    if (cache && !object.template getComponent<Drawable>() && !object.template getComponent<MeshRenderer>())
                        cache->markEmpty(object.slot());
#endif
                return {};
            }
#if !ALPHA_PS1
            if (nativeGeometry && sprite) {
                const auto first = frame.commandCount();
                auto status = atlas.paint(storage, object, transform, rectangle, sprite, drawable);
                if (status) frame.canvasFrom(first, object.components());
                return status;
            }
#endif
            return atlas.paint(storage, object, transform, rectangle, sprite, drawable);
        }, [&](auto& object, const Rectangle*& out) {
#if ALPHA_PS1 && ALPHA_SCENE_VIEW_COMPONENTS
            if (!camera.visible(object)) return true;
#endif
            return atlas.cachedRectangle(object, out);
        });
    });
}

}
