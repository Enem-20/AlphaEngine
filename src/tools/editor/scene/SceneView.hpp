#pragma once

#include "Project.hpp"
#include <Alpha/Engine/Authoring/MeshTarget.hpp>
#include "TransformTool.hpp"
#include "Marquee.hpp"
#include "SceneNavigation.hpp"
#include "ScenePicker.hpp"
#include <cmath>

namespace Editor {
using Alpha::Engine::Authoring::PreviewTiles;
class SceneView {
    SceneSnapshot snapshot_;
    ScenePicker picker_;
    Marquee marquee_;
    GameMeshRenderer meshes_;
    SceneCamera camera_;
    float fieldOfView_{};
    bool active_{};

  public:
    SceneCamera& camera() { return camera_; }
    Marquee& marquee() { return marquee_; }
    void reset() {
        camera_.reset();
        snapshot_.tiles = 0;
        picker_ = {};
        marquee_.cancel();
    }
    void release() {
        marquee_.cancel();
        if (!active_) return;
        active_ = false;
        picker_ = {};
        snapshot_ = {};
        meshes_ = {};
    }
    void controls(Surface& ui, int x, Navigation& nav, int y = 44) {
        if (ui.button({x, y, 58, 22}, "Camera", !camera_.detached())) nav.reset = true;
        auto turn = [&](int left, int width, const char* label, float dx, float dy) {
            if (ui.button({x + left, y, width, 22}, label)) {
                nav.mode = Navigation::Orbit;
                nav.dx = dx;
                nav.dy = dy;
            }
        };
        turn(59, 33, "<", 60, 0);
        turn(93, 33, ">", -60, 0);
        turn(127, 36, "Up", 0, 40);
        turn(164, 48, "Down", 0, -40);
        if (ui.button({x + 213, y, 26, 22}, "-")) nav = {.mode = Navigation::Dolly, .dx = -40};
        if (ui.button({x + 240, y, 26, 22}, "+")) nav = {.mode = Navigation::Dolly, .dx = 40};
    }
    Status draw(Runtime& runtime, Surface& ui, Alpha::Engine::Levels::View view, Document& document,
                TransformTool& transform, const Navigation& nav, PreviewTiles& tiles, auto&& select,
                auto&& selectGroup, auto&& surface, bool blocked, auto&& collectOverlay) {
        using namespace Alpha::Engine::Levels;
        auto& edit = document.edit;
        active_ = true;
        auto& scene = edit.scene();
        auto& camera = scene.objects[scene.camera()];
        const auto mask = camera.cameraMask();
        if (auto fov = camera.cameraFov(); fov != fieldOfView_) {
            fieldOfView_ = fov;
            snapshot_.tiles = 0;
            picker_.invalidate();
        }
        Box frame{view.x, view.y, int(view.width), int(view.height)};
        auto selected3D = [&]() -> const Object* {
            const auto* item = edit.object();
            return item && item->spatial() ? item : nullptr;
        };
        auto update = [&](const Navigation& input) {
            const auto* item = selected3D();
            if (input.focus && item && item->rendererType() == "MeshRenderer") {
                auto model = runtime.resources().load<Model>(item->model);
                if (model && !(**model).vertices.empty()) {
                    auto pose = item->placement().transform();
                    auto bounds = Authoring::meshBounds((**model).vertices, pose, Basis(pose.rotation));
                    return camera_.update(camera, item, frame, input, &bounds);
                }
            }
            return camera_.update(camera, item, frame, input);
        };
        auto eye = update(nav);
        Authoring::MeshTarget<Alpha::Engine::Levels::Target, Box> paintTarget{runtime,meshes_,{runtime.draw(),view},frame,tiles};
        std::vector<int> selection;
        auto draw = [&](auto& target, bool pick) {
            return render(
                runtime, view, eye, Camera3D{fieldOfView_}, unsigned(scene.objects.size()),
                [&](unsigned i, bool secondary) -> Mesh {
                    const auto& object = scene.objects[i];
                    if (!object.spatial() || !object.renderable() || (secondary && !object.extraPrimitive()) ||
                        !(object.renderMask() & mask)) return {Role::Camera, {}, 0};
                    auto p = object.placement();
                    auto* paint = pick ? nullptr : surface(secondary ? object.extraPrimitive()->material : object.material);
                    if (paint) paintTarget.paints.push_back(paint);
                    if (secondary) return {p.secondary.shape, p.primitiveTransform(), p.secondary.color, paint};
                    return {p.role, p.transform(), p.rgb(), paint, p.model};
                },
                target, edit.index, pick, &meshes_, pick ? nullptr : &selection);
        };
        const bool pointing = !blocked && ui.hover(frame) && !nav.moving() && !marquee_.active() && !transform.dragging() &&
                              (ui.mouse.pressed || (!ui.mouse.down && !ui.mouse.released));
        bool gizmoHit = false;
        if (transform.gizmoEnabled() && pointing && selected3D() &&
            edit.selected(edit.index) &&
            edit.object()->parts.legacyCamera == false) {
            const int axis = TransformTool::hit3D(ui.mouse.x, ui.mouse.y, *edit.object(), eye, camera, frame,
                                                  transform.mode());
            gizmoHit = axis >= 0;
            if (gizmoHit && ui.mouse.pressed) {
                transform.selectAxis(axis);
                transform.begin(document, ui.mouse.x, ui.mouse.y);
            }
        }
        auto marker = [](const Object& object) {
            return object.spatial() && !object.renderable() && object.parts.legacyCamera == false;
        };
        if (!gizmoHit && pointing && ui.mouse.pressed) {
            auto pick = [&]() -> Result<int> {
                for (int i = int(scene.objects.size()); i-- > 0;) {
                    const auto& object = scene.objects[i];
                    if (marker(object) && TransformTool::marker(object, eye, camera, frame).contains(ui.mouse.x, ui.mouse.y))
                        return i;
                }
                return picker_.pick(edit, frame, eye, runtime.assetRevision(), int(ui.mouse.x), int(ui.mouse.y),
                                    [&](auto& target) { return draw(target, true); });
            };
            auto hit = pick();
            if (!hit) return fail(hit.error());
            const bool wasSelected = *hit >= 0 && edit.selected(*hit);
            const bool modified = ui.gestures.control || ui.gestures.shift;
            auto originalSelection = modified ? edit.selection() : std::vector<int>{};
            if (*hit >= 0 || !modified)
                select(*hit, modified);
            if (wasSelected && !modified && !ui.gestures.twice && !transform.gizmoEnabled() && edit.selected(*hit)) {
                transform.selectAxis(0);
                transform.begin(document, ui.mouse.x, ui.mouse.y);
            }
            if (!wasSelected) marquee_.begin(ui.mouse, *hit, std::move(originalSelection));
            if (ui.mouse.pressed && ui.gestures.twice && edit.object()) eye = update({.focus = true});
        }
        auto collect = [&](float left, float top, float right, float bottom, auto include) {
            const Basis basis(eye.rotation);
            const float focal = frame.h / (2 * std::tan(fieldOfView_ * .01745329252f * .5f));
            for (int i = 0; i < int(scene.objects.size()); ++i) {
                const auto& object = scene.objects[i];
                if (!object.spatial() || object.parts.legacyCamera || (object.renderable() && !(object.renderMask() & mask)))
                    continue;
                const auto position = object.placement().transform().position;
                const auto point = basis.local({position.x - eye.position.x, position.y - eye.position.y,
                                                position.z - eye.position.z});
                const float depth = -point.z;
                if (depth <= .01f)
                    continue;
                const float px = frame.x + frame.w * .5f + point.x * focal / depth;
                const float py = frame.y + frame.h * .5f - point.y * focal / depth;
                if (px < left || px > right || py < top || py > bottom)
                    continue;
                include(i);
            }
            collectOverlay(left, top, right, bottom, include);
        };
        auto box = marquee_.update(ui.mouse, nav.moving(), frame, int(scene.objects.size()), collect, selectGroup);
        selection = edit.selection();
        marquee_.mergeInto(selection);
        Status result;
        if (!box && snapshot_.matches(edit,frame,eye,runtime.assetRevision(),tiles.revision()))
            result = tiles.present(runtime.draw(),frame);
        else {
            snapshot_.tiles = 0;
            result = draw(paintTarget, false);
            if (result && paintTarget.tiled && !box)
                snapshot_.remember(edit,frame,eye,runtime.assetRevision(),tiles.revision());
        }
        for (int i = 0; i < int(scene.objects.size()); ++i) {
            const auto& object = scene.objects[i];
            if (marker(object))
                TransformTool::drawMarker(ui, frame, TransformTool::marker(object, eye, camera, frame),
                                          edit.selected(i) || marquee_.contains(i));
        }
        if (box) ui.outline(*box, Palette::handle);
        if (transform.gizmoEnabled() && selected3D() && edit.selected(edit.index) &&
            edit.object()->parts.legacyCamera == false)
            TransformTool::draw3D(ui, frame, *edit.object(), eye, camera, transform.mode(), transform.activeAxis());
        return result;
    }
};
}
