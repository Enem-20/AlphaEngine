#pragma once

#include "SceneView.hpp"
#include "CanvasView.hpp"
#include "SceneShortcuts.hpp"

namespace Editor {
class SceneController {
    Document& document_;
    Surface& ui_;

public:
    SceneView world;
    TransformTool transform;
    SceneMouse mouse;
    CanvasView canvasView;
    Navigation navigation;
    Box area{};
    float scale{1.f};
    bool grid{true}, snap{};

    SceneController(Document& document, Surface& ui)
        : document_(document), ui_(ui), canvasView(document, ui, transform) {}

    void copySettings(const SceneController& from) {
        grid = from.grid;
        snap = from.snap;
        transform.copySettings(from.transform);
    }

    void reset() {
        transform.cancel();
        mouse.cancel();
        navigation = {};
        canvasView.canvas = {};
        world.reset();
    }

    bool shortcut(auto pressed) {
        auto spatial = [&] { return document_.edit.scene().spatial(); };
        return SceneShortcuts::handle(pressed, transform, navigation, spatial, snap);
    }

    static int toolbarSpace(int width, bool spatial) {
        const int left = width - (spatial ? 333 : 313);
        if (left >= (spatial ? 185 : 285) + 172) return spatial ? 185 : 285;
        if (left >= 185 + 172) return 185;
        if (left >= 88 + 172) return 88;
        return left;
    }
    void controls(Box region, bool spatial, auto dialogueToolbar) {
        const int w = region.w, right = region.x + w + 2, y = region.y + 4;
        const int start = toolbarSpace(w, spatial);
        const int space = w - (spatial ? 333 : 313) - start;
        if (space >= 172)
            transform.controls(ui_, region.x + start, y, spatial, snap, space >= 242);
        if (spatial && w >= 360) world.controls(ui_, right - 274, navigation, y);
        if (w >= (spatial ? 430 : 400)) {
            const int x = right - (spatial ? 333 : 313);
            if (ui_.button({x, y, 57, 22}, "Focus", false, document_.edit.object() != nullptr))
                navigation.focus = true;
        }
        if (spatial || w < 342 || dialogueToolbar(Box{right - 254, y, 246, 22})) return;
        const auto& scene = document_.edit.scene();
        const auto& camera = canvasView.canvas;
        const bool centered = camera.zoom == 1 && camera.x == scene.canvasWidth * .5f && camera.y == scene.canvasHeight * .5f;
        if (ui_.button({right - 254, y, 50, 22}, "Fit", centered)) navigation.reset = true;
        if (ui_.button({right - 202, y, 60, 22}, "Grid", grid)) grid = !grid;
        if (ui_.button({right - 140, y, 24, 22}, "-")) transform.adjustSnap(false, -1);
        if (ui_.button({right - 114, y, 80, 22}, "Snap " + transform.snapLabel(false), snap)) snap = !snap;
        if (ui_.button({right - 32, y, 24, 22}, "+")) transform.adjustSnap(false, 1);
    }

    Alpha::Engine::Levels::View fit(Box region, const Scene& source, bool letterbox) {
        Alpha::Engine::Levels::View view{0, 0, unsigned(std::max(1, region.w - 24)),
                                       unsigned(std::max(1, region.h - 23))};
        scale = view.fit(source.canvasWidth, source.canvasHeight);
        const int w = int(view.width), h = int(view.height);
        const int x = region.x + (region.w - w) / 2, y = region.y + (region.h - h) / 2;
        area = {x, y, w, h};
        if (letterbox) {
            ui_.fill({region.x, region.y, region.w, y - region.y}, Palette::inset);
            ui_.fill({region.x, y, x - region.x, h}, Palette::inset);
            ui_.fill({x + w, y, region.x + region.w - x - w, h}, Palette::inset);
            ui_.fill({region.x, y + h, region.w, region.y + region.h - y - h}, Palette::inset);
        }
        view.x = x;
        view.y = y;
        return view;
    }

    Status drawWorld(Runtime& runtime, Alpha::Engine::Levels::View view, PreviewTiles& tiles,
                     auto select, auto group, auto material) {
        auto& edit = document_.edit;
        auto& camera = edit.scene().objects[edit.scene().camera()];
        transform.update(document_, ui_.mouse, snap, area, world.camera().eye(camera));
        auto status = world.draw(runtime, ui_, view, document_, transform, navigation, tiles, select, group, material);
        if (ui_.click(area) && !navigation.moving() && world.objectCanTransform() && edit.object() &&
            !ui_.gestures.twice && !transform.gizmoEnabled()) {
            transform.selectAxis(0);
            transform.begin(document_, ui_.mouse.x, ui_.mouse.y);
        }
        return status;
    }

    Status drawCanvas(GameFrame& frame, Box region, bool dialogue, bool& styled,
                      auto select, auto group, auto sprite, auto material) {
        return canvasView.draw(frame, navigation, {area, region, scale, snap, grid, dialogue},
                           styled, select, group, sprite, material);
    }
};
}
