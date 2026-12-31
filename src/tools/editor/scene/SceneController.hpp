#pragma once

#include "SceneView.hpp"
#include "CanvasView.hpp"
#include "SceneShortcuts.hpp"
#include "SceneToolbar.hpp"
#include "SceneEdits.hpp"
#include "DropdownButton.hpp"

namespace Editor {
class SceneController {
    Document& document_;
    Surface& ui_;
    bool overlayGrid_{};
    DropdownButton stepMenu_;
    std::string bakeMessage_;
    void bake(bool clear) {
        Authoring::SceneLighting lighting;
        auto status = lighting.bake(document_.edit.scene().objects,clear);
        if (!status) { bakeMessage_=status.error(); return; }
        bakeMessage_.clear();
        document_.store(clear ? "Clear baked lighting" : "Bake 3D lighting");
    }
    WorldStepLabels worldLabels_;
    bool stepSpatial_{};
    TransformTool::Mode stepMode_{};

public:
    SceneView world;
    TransformTool transform;
    SceneMouse mouse;
    CanvasView canvasView;
    Navigation navigation;
    Box area{};
    float scale{1.f};
    bool grid{true}, snap{}, readOnly{};

    SceneController(Document& document, Surface& ui)
        : document_(document), ui_(ui), canvasView(document, ui, transform) {}

    void copySettings(const SceneController& from) {
        stepMenu_.close();
        grid = from.grid;
        overlayGrid_ = from.overlayGrid_;
        snap = from.snap;
        transform.copySettings(from.transform);
    }

    void reset() {
        stepMenu_.close();
        transform.cancel();
        mouse.cancel();
        navigation = {};
        canvasView.cancel();
        canvasView.canvas = {};
        world.reset();
    }

    bool spatialNavigation() const {
        auto& edit = document_.edit;
        const auto* object = edit.object();
        return object ? object->spatial() : edit.scene().spatial();
    }

    void placeNewObject(Object& object, int x, int y) {
        const auto& scene = document_.edit.scene();
        if (object.spatial()) {
            auto project = [&](const Object& camera) {
                return TransformTool::point(world.camera().eye(camera), camera, area, x, y);
            };
            const int camera = scene.camera();
            // An Origin gets its temporary preview camera on the next sync.
            auto position = camera >= 0 ? project(scene.objects[camera]) : project(SceneEdits::camera());
            const float step = snap ? transform.snapMove3D() : .01f;
            auto coordinate = [step](float v) {
                return int(std::round(std::clamp(std::round(v / step) * step * 100.f, -100000.f, 100000.f)));
            };
            object.x = coordinate(position.x);
            object.y = coordinate(position.y);
            object.z = coordinate(position.z);
        } else {
            auto camera = canvasView.canvas;
            camera.update({}, nullptr, area, scale, scene.canvasWidth, scene.canvasHeight);
            const float pixels = scale * camera.zoom;
            const int step = snap ? transform.snapMove2D() : 1;
            auto coordinate = [pixels, step](float value, float origin, int limit) {
                return int(std::clamp(std::round((value - std::round(origin)) / pixels / step) * step, 0.f, float(limit)));
            };
            object.x = coordinate(x, area.x + area.w * .5f - camera.x * pixels, scene.canvasWidth);
            object.y = coordinate(y, area.y + area.h * .5f - camera.y * pixels, scene.canvasHeight);
        }
    }

    bool shortcut(auto pressed) {
        auto spatial = [&] { return spatialNavigation(); };
        return SceneShortcuts::handle(pressed, transform, navigation, spatial, snap);
    }

    void beginToolbar() { stepMenu_.beginFrame(); }
    SceneToolbar toolbar(Box region, bool spatial, bool keepTitle) const {
        const auto* selected = document_.edit.object();
        const bool overlay = spatial && selected && !selected->spatial();
        const bool lighting = spatial && selected && selected->spatial() &&
            std::ranges::any_of(selected->components,[](const auto& c){ return c.type=="Light3D" || c.type=="Surface3D"; });
        auto bar = SceneToolbar::layout(region, spatial && !overlay, keepTitle, ColliderTool::available(selected),lighting);
        bar.overlay = overlay;
        return bar;
    }
    bool choosingStep() const { return stepMenu_.active(); }
    void drawSteps(Window* window) {
        if (auto selected = stepMenu_.draw(ui_, window); selected >= 0)
            transform.chooseSnap(stepSpatial_, selected);
    }
    void controls(const SceneToolbar& bar, auto dialogueToolbar) {
        using Mode = TransformTool::Mode;
        if (transform.mode() == Mode::Collider && !ColliderTool::available(document_.edit.object()))
            transform.setMode(Mode::Move);
        if (bar.tools.w) transform.controls(ui_, bar.tools.x, bar.tools.y);
        if (bar.collider.w && ui_.button(bar.collider, "Collider", transform.mode() == Mode::Collider))
            transform.setMode(transform.mode() == Mode::Collider ? Mode::Move : Mode::Collider);
        if (!bar.bake.w) bakeMessage_.clear();
        if (bar.bake.w && ui_.button(bar.bake,"Bake",false,!readOnly)) bake(false);
        if (bar.clearBake.w && ui_.button(bar.clearBake,"Clear bake",false,!readOnly)) bake(true);
        if (bar.focus.w && ui_.button(bar.focus, bar.focus.w > 22 ? "Focus" : "F", false, document_.edit.object()))
            navigation.focus = true;
        if (bar.dialogue.w && dialogueToolbar(bar.dialogue)) return;
        if (bar.spatial) {
            if (bar.camera.w && ui_.button(bar.camera, bar.camera.w >= 58 ? "Camera" : "Cam", !world.camera().detached()))
                navigation.reset = true;
        } else {
            const auto& scene = document_.edit.scene();
            const auto& camera = canvasView.canvas;
            const bool fit = camera.zoom == 1 && camera.x == scene.canvasWidth * .5f && camera.y == scene.canvasHeight * .5f;
            if (bar.camera.w && ui_.button(bar.camera, "Fit", fit)) navigation.reset = true;
            auto& showGrid = bar.overlay ? overlayGrid_ : grid;
            if (bar.grid.w && ui_.button(bar.grid, "Grid", showGrid)) showGrid = !showGrid;
        }
        if (!bar.step.w) return;
        if (ui_.button(bar.snap, bar.snap.w > 22 ? "Snap" : "S", snap)) snap = !snap;
        if (stepSpatial_ != bar.spatial || stepMode_ != transform.mode()) stepMenu_.close();
        stepSpatial_ = bar.spatial;
        stepMode_ = transform.mode();
        auto steps = transform.snapSteps(bar.spatial);
        if (bar.spatial && stepMode_ == TransformTool::Mode::Move) {
            const auto& scene = document_.edit.scene();
            steps.labels = worldLabels_.get(scene.unitScale, scene.unitAlias);
        }
        stepMenu_.button(ui_, bar.step, steps.labels, steps.index, {}, false);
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

    struct Projection {
        Document* scene{};
        bool manipulable{};
    };
    Status drawWorld(Runtime& runtime, Alpha::Engine::Levels::View view, PreviewTiles& tiles,
                     auto select, auto group, auto material, bool& styled, auto sprite, Projection live = {}) {
        auto& doc = live.scene ? *live.scene : document_;
        const bool locked = live.scene ? !live.manipulable : readOnly;
        auto& edit = doc.edit;
        const auto& scene = edit.scene();
        const bool spatial = spatialNavigation();
        if (locked && transform.dragging()) transform.cancel();
        if (spatial && transform.dragging())
            transform.update(doc, ui_.mouse, snap, area, world.camera().eye(scene.objects[scene.camera()]), 1.f, live.scene != nullptr);
        const Navigation idle{.context = navigation.context};
        auto backdrop = [&](bool blocked, auto collect) {
            return world.draw(runtime, ui_, view, doc, transform, spatial ? navigation : idle, tiles,
                              select, group, material, blocked, collect, locked, snap, live.scene != nullptr);
        };
        auto status = !scene.mixed() ? backdrop(false, [](float, float, float, float, auto) {}) :
            canvasView.draw(runtime.draw(), spatial ? idle : navigation,
                               {area, area, scale, snap, !spatial && overlayGrid_, false, locked, &world.marquee(), live.scene},
                               styled, select, group, sprite, material, backdrop);
        if (!bakeMessage_.empty()) ui_.text({area.x+8,area.y+30,area.w-16,22},bakeMessage_,Palette::error);
        return status;
    }

    Status drawCanvas(GameFrame& frame, Box region, bool dialogue, bool& styled,
                      auto select, auto group, auto sprite, auto material, Projection live = {}) {
        const bool locked = live.scene ? !live.manipulable : readOnly;
        return canvasView.draw(frame, navigation, {area, region, scale, snap, grid, dialogue, locked, nullptr, live.scene},
                           styled, select, group, sprite, material);
    }
};
}
