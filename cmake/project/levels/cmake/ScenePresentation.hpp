#pragma once

#include <Alpha/Engine/Game.hpp>
#include "Geometry.hpp"

namespace Gameplay {
struct ScenePresentation {
    using Runtime = Alpha::Engine::Runtime;
    using Status = Alpha::Engine::Status;
    static Layout::View drawable(const auto& window) {
        auto width = window->width().value_or(0), height = window->height().value_or(0);
#if !ALPHA_PS1
        if (auto mouse = window->pointer(); mouse && mouse->drawableWidth > 0 && mouse->drawableHeight > 0) {
            width = mouse->drawableWidth;
            height = mouse->drawableHeight;
        }
#endif
        return {0, 0, width, height};
    }
    static Status fitCanvas(Runtime& runtime, Layout::View& view, const Layout::Level& level, bool noLens, [[maybe_unused]] bool hasCanvas) {
        auto window = runtime.windows().main();
        if (!window) return {};
        const auto size = drawable(window);
        const auto width = size.width, height = size.height;
        if (!width || !height) return {};
        view = {0, 0, width, height};
        Alpha::Engine::Camera2D camera{};
#if !ALPHA_PS1 || ALPHA_SCENE_MIXED
        if (noLens || hasCanvas) {
#else
        if (noLens) {
#endif
            const float scale = view.fit(level.canvasWidth, level.canvasHeight);
            camera = {-view.x / scale, -view.y / scale, scale};
#if ALPHA_PS1
#if ALPHA_SCENE_MIXED
            if (!noLens) {
                camera.x = (level.canvasWidth - width / scale) * .5f;
                camera.y = (level.canvasHeight - height / scale) * .5f;
            }
#endif
            view = {0, 0, unsigned(level.canvasWidth), unsigned(level.canvasHeight)};
#endif
        }
        if (auto current = window->camera(); current && *current == camera) return {};
        return window->setCamera(camera.x, camera.y, camera.zoom);
    }
    static Status draw(Runtime& runtime, const auto& objects, [[maybe_unused]] const auto& active,
                       int selected, Layout::View view) {
        using namespace Alpha::Engine;
#if !ALPHA_PS1 || ALPHA_SCENE_MIXED
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE && (ALPHA_EDITOR || ALPHA_SCENE_SPLIT_SCREEN)
        // Split views are already in screen coordinates. A second fit to
        // the full-window canvas would erase the selected viewport.
        const bool mixed = selected >= 0 && active.hasCanvas && objects.viewPlayer < 0;
#else
        const bool mixed = selected >= 0 && active.hasCanvas;
#endif
#if !ALPHA_PS1
        if (mixed) {
            auto& frame = runtime.draw();
            const auto first = frame.commandCount();
            const auto& level = objects.currentLevel();
            Layout::View canvas{0, 0, unsigned(level.canvasWidth), unsigned(level.canvasHeight)};
            if (auto status = drawWorld(runtime, objects, selected, canvas); !status) return status;
            frame.setLayer(first, DrawCommand::Layer::Projected);
            if (auto window = runtime.windows().main()) {
                const auto size = drawable(window);
                frame.meshViewport(RenderFrame::MeshViewport::fit(view.x, view.y, view.width, view.height,
                                                                 size.width, size.height));
            }
        }
#else
        if (mixed) {
            if (auto status = drawWorld(runtime, objects, selected, view); !status) return status;
            runtime.draw().beginCanvas();
        }
#endif
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_SPRITES
        if (active.sprites) {
            const auto& scene = objects.currentLevel();
#if !ALPHA_PS1 || ALPHA_SCENE_MIXED
#if ALPHA_PS1
            const auto first = runtime.draw().commandCount();
#endif
            const auto area = mixed ? Layout::View{0, 0, unsigned(scene.canvasWidth), unsigned(scene.canvasHeight)} : view;
#else
            const auto& area = view;
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
            const auto clipSlots = objects.objectCount();
#else
            const auto clipSlots = scene.count;
#endif
            for (unsigned i = 0; i < clipSlots; ++i) {
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
                const auto* clip = i < scene.count ? scene.objects[i].clip : objects.spriteClip(i);
#else
                const auto* clip = scene.objects[i].clip;
#endif
                if (!clip) continue;
                auto* item = objects.object(runtime, i);
                if (!item || !item->active()) continue;
                auto* shape = item->template getComponent<Rectangle>();
                if (!shape) continue;
#if !ALPHA_PS1
                const auto start = runtime.draw().commandCount();
#elif ALPHA_SCENE_VIEW_COMPONENTS
                const auto* channels = selected >= 0 ? objects.object(runtime, selected)->template getComponent<CameraView>() : nullptr;
                const auto* bits = item->template getComponent<RenderMask>();
                const auto* layer = item->template getComponent<RenderLayer>();
                if ((layer && !layer->visible) || !((channels ? channels->mask : ~0u) & (bits ? bits->bits : 1u))) continue;
#endif
                if (auto status = clip->paint(runtime, active.seconds, runtime.draw().pose(*item), *shape,
                                              area.x, area.y, float(area.width) / scene.canvasWidth); !status) return status;
#if !ALPHA_PS1
                if (mixed || item->template getComponent<RenderMask>() || item->template getComponent<RenderLayer>())
                    runtime.draw().canvasFrom(start, item->components());
#endif
            }
#if ALPHA_PS1 && ALPHA_SCENE_MIXED
            if (mixed) runtime.draw().setLayer(first, DrawCommand::Layer::Canvas);
#endif
        }
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_MIXED
        if (mixed) return {};
#endif
        if (selected < 0) return {};
        return drawWorld(runtime, objects, selected, view);
    }
    static Status drawWorld(Runtime& runtime, const auto& objects, int selected, Layout::View viewport) {
        using namespace Alpha::Engine;
#if !ALPHA_PS1
        const auto device = runtime.capabilities();
        if (!device) return fail(device.error());
        if (device->nativeGeometry) return {};
#endif
        auto* eye = objects.object(runtime, selected);
#if !ALPHA_PS1 || ALPHA_SCENE_VIEW_COMPONENTS
        const auto* cameraView = eye->template getComponent<CameraView>();
#endif
        Layout::Target target{runtime.draw(), viewport};
#if !ALPHA_PS1 || ALPHA_SCENE_LIGHTING_3D
        Lighting3D lights;
        if (runtime.mayHaveComponent<Light3D>() || runtime.mayHaveComponent<ReflectionProbe3D>()) {
            auto status = collectLighting(lights, [&](auto visit) {
                for (unsigned i = 0; i < objects.objectCount(); ++i) {
                    auto* item = objects.object(runtime, i);
                    if (!item || !item->active()) continue;
#if !ALPHA_PS1 || ALPHA_SCENE_VIEW_COMPONENTS
                    const auto* layers = item->template getComponent<RenderMask>();
                    if (!((cameraView ? cameraView->mask : ~0u) & (layers ? layers->bits : 1u))) continue;
#endif
                    visit(i + 1, *item);
                }
            }, runtime.draw().interpolation());
            if (!status) return status;
        }
        auto surface = [&](unsigned i) {
            const auto* material = objects.object(runtime, i)->template getComponent<Surface3D>();
            return material ? *material : Surface3D{};
        };
#endif
        return Layout::render(
            runtime, viewport, runtime.draw().pose(*eye), *eye->template getComponent<Camera3D>(), objects.objectCount(),
            [&](unsigned i) -> Layout::Mesh {
                auto* item = objects.object(runtime, i);
                if (!item || !item->active())
                    return {Layout::Role::Camera, {}, 0};
                const auto* primitive = item->template getComponent<Layout::Primitive3D>();
                if (!primitive) return {Layout::Role::Camera, {}, 0};
#if !ALPHA_PS1 || ALPHA_SCENE_VIEW_COMPONENTS
                const auto* layers = item->template getComponent<RenderMask>();
                const auto* layer = item->template getComponent<RenderLayer>();
                if ((layer && !layer->visible) || !((cameraView ? cameraView->mask : ~0u) & (layers ? layers->bits : 1u)))
                    return {Layout::Role::Camera, {}, 0};
#endif
                auto transform = runtime.draw().pose(*item);
                const Material* paint = item->template getComponent<Material>();
#if !ALPHA_PS1 || ALPHA_SCENE_MULTI_RENDERER
                if (const auto* separate = item->template getComponent<Layout::PrimitiveMaterial>()) {
                    transform.scale.x *= separate->scale.x;
                    transform.scale.y *= separate->scale.y;
                    transform.scale.z *= separate->scale.z;
                    paint = separate->value.source.empty() ? nullptr : &separate->value;
                }
#endif
                return {primitive->role(), transform, primitive->color, paint};
            },
            target
#if !ALPHA_PS1 || ALPHA_SCENE_LIGHTING_3D
            , -1, false, nullptr, nullptr, nullptr, &lights, surface
#endif
        );
    }
};
}
