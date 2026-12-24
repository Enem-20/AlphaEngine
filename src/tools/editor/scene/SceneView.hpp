#pragma once

#include "Project.hpp"
#include <Alpha/Engine/Authoring/MeshTarget.hpp>
#include "TransformTool.hpp"
#include "SceneNavigation.hpp"
#include "SceneSnapshot.hpp"
#include <cmath>

namespace Editor {
using Alpha::Engine::Authoring::PreviewTiles;
class SceneView {
    SceneSnapshot snapshot_;
    GameMeshRenderer meshes_;
    SceneCamera camera_;
    bool selecting_{}, additive_{};
    bool objectCanTransform_{};
    float marqueeX_{}, marqueeY_{};
    std::vector<int> marqueeBase_, marqueePreview_;

  public:
    SceneCamera& camera() { return camera_; }
    bool objectCanTransform() const { return objectCanTransform_; }
    void reset() {
        camera_.reset();
        snapshot_.tiles = 0;
        selecting_ = false;
        marqueeBase_.clear();
        marqueePreview_.clear();
    }
    void release() {
        selecting_ = false;
        marqueeBase_.clear();
        marqueePreview_.clear();
        if (snapshot_.objects.empty()) return;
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
                auto&& selectGroup, auto&& surface) {
        using namespace Alpha::Engine::Levels;
        auto& edit = document.edit;
        objectCanTransform_ = false;
        auto& scene = edit.scene();
        auto& camera = scene.objects[scene.camera()];
        Box frame{view.x, view.y, int(view.width), int(view.height)};
        auto update = [&](const Navigation& input) {
            const auto* item = edit.object();
            if (input.focus && item && item->role == "Model") {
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
        auto selection = edit.selection();
        auto draw = [&](auto& target, bool pick) {
            return render(
                runtime, view, eye, Camera3D{float(camera.width)}, unsigned(scene.objects.size()),
                [&](unsigned i) -> Mesh {
                    auto p = scene.objects[i].placement();
                    auto* paint = pick ? nullptr : surface(scene.objects[i].material);
                    if (paint) paintTarget.paints.push_back(paint);
                    return {p.role, p.transform(), scene.objects[i].rgb(), paint, p.model};
                },
                target, edit.index, pick, &meshes_, pick ? nullptr : &selection);
        };
        bool gizmoHit = false;
        if (transform.gizmoEnabled() && ui.click(frame) && !nav.moving() && edit.object() &&
            edit.selected(edit.index) &&
            edit.object()->role != "Camera") {
            const int axis = TransformTool::hit3D(ui.mouse.x, ui.mouse.y, *edit.object(), eye, camera, frame,
                                                  transform.mode());
            if (axis >= 0) {
                transform.selectAxis(axis);
                transform.begin(document, ui.mouse.x, ui.mouse.y);
                gizmoHit = true;
            }
        }
        if (!gizmoHit && ui.click(frame) && !nav.moving()) {
            Authoring::TrianglePicker pick{int(ui.mouse.x) - view.x, int(ui.mouse.y) - view.y};
            if (auto status = draw(pick, true); !status) return status;
            if (pick.hit >= 0) {
                const bool wasSelected = edit.selected(pick.hit);
                const bool modified = ui.gestures.control || ui.gestures.shift;
                select(pick.hit, modified);
                objectCanTransform_ = wasSelected && !modified && edit.selected(pick.hit);
            } else {
                additive_ = ui.gestures.control || ui.gestures.shift;
                marqueeBase_ = additive_ ? edit.selection() : std::vector<int>{};
                if (!additive_)
                    select(-1, false);
                selecting_ = true;
                marqueeX_ = ui.mouse.hasEdgePositions ? ui.mouse.pressX : ui.mouse.x;
                marqueeY_ = ui.mouse.hasEdgePositions ? ui.mouse.pressY : ui.mouse.y;
            }
            if (ui.gestures.twice && edit.object()) eye = update({.focus = true});
        }
        if (nav.moving()) {
            selecting_ = false;
            marqueePreview_.clear();
        }
        auto updateMarquee = [&](float x, float y) {
            x = std::clamp(x, float(frame.x), float(frame.x + frame.w));
            y = std::clamp(y, float(frame.y), float(frame.y + frame.h));
            const float left = std::min(marqueeX_, x), top = std::min(marqueeY_, y);
            const float right = std::max(marqueeX_, x), bottom = std::max(marqueeY_, y);
            marqueePreview_ = marqueeBase_;
            const Basis basis(eye.rotation);
            const float focal = frame.h / (2 * std::tan(camera.width * .01745329252f * .5f));
            int active = marqueeBase_.empty() ? -1 : marqueeBase_.back();
            for (int i = 0; i < int(scene.objects.size()); ++i) {
                const auto& object = scene.objects[i];
                if (object.role == "Camera")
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
                if (std::ranges::find(marqueePreview_, i) == marqueePreview_.end())
                    marqueePreview_.push_back(i);
                active = i;
            }
            return std::pair{active, Box{int(left), int(top), int(right - left), int(bottom - top)}};
        };
        if (selecting_ && ui.mouse.down) {
            auto [active, box] = updateMarquee(ui.mouse.x, ui.mouse.y);
            static_cast<void>(active);
            ui.outline(box, 0x62b8ff);
        } else if (selecting_ && ui.mouse.released) {
            const float x = ui.mouse.hasEdgePositions ? ui.mouse.releaseX : ui.mouse.x;
            const float y = ui.mouse.hasEdgePositions ? ui.mouse.releaseY : ui.mouse.y;
            auto [active, box] = updateMarquee(x, y);
            static_cast<void>(box);
            selectGroup(std::move(marqueePreview_), active, active);
            marqueePreview_.clear();
            selecting_ = false;
        }
        selection = edit.selection();
        for (int i : marqueePreview_)
            if (std::ranges::find(selection, i) == selection.end())
                selection.push_back(i);
        Status result;
        if (snapshot_.matches(edit,frame,eye,runtime.assetRevision(),tiles.revision()))
            result = tiles.present(runtime.draw(),frame);
        else {
            snapshot_.tiles = 0;
            result = draw(paintTarget, false);
            if (result && paintTarget.tiled)
                snapshot_.remember(edit,frame,eye,runtime.assetRevision(),tiles.revision());
        }
        if (transform.gizmoEnabled() && edit.object() && edit.selected(edit.index) &&
            edit.object()->role != "Camera")
            TransformTool::draw3D(ui, frame, *edit.object(), eye, camera, transform.mode(), transform.activeAxis());
        return result;
    }
};
}
