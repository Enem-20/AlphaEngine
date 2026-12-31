#pragma once

#include "Project.hpp"
#include "EditorProject.hpp"
#include <Alpha/Engine/Authoring/MeshTarget.hpp>
#include <Alpha/Engine/Authoring/SceneLighting.hpp>
#include <Alpha/Engine/Authoring/AnimationPreview.hpp>
#include <chrono>
#include <cstdio>
#include "TransformTool.hpp"
#include "RouteTool.hpp"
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
    RouteTool route_;
    Authoring::AnimationPreview animation_;
    Authoring::SceneLighting lighting_;
    int animationPage_{-1};
    using Clock = std::chrono::steady_clock;
    Clock::time_point previous_{};
    float fieldOfView_{};
    bool active_{};

  public:
    SceneCamera& camera() { return camera_; }
    Marquee& marquee() { return marquee_; }
    void reset() {
        route_ = {};
        camera_.reset();
        animation_ = {};
        snapshot_.tiles = 0;
        picker_ = {};
        marquee_.cancel();
    }
    void release() {
        marquee_.cancel();
        if (!active_) return;
        active_ = false;
        animation_ = {};
        picker_ = {};
        snapshot_ = {};
        meshes_ = {};
    }
    Status draw(Runtime& runtime, Surface& ui, Alpha::Engine::Levels::View view, Document& document,
                TransformTool& transform, const Navigation& nav, PreviewTiles& tiles, auto&& select,
                auto&& selectGroup, auto&& surface, bool blocked, auto&& collectOverlay, bool readOnly = false,
                bool snap = false, bool transient = false) {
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
        const auto now = Clock::now();
        if (animationPage_!=int(edit.page)) {
            animationPage_=int(edit.page);
            animation_ = {};
        }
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
        const bool animated = !animation_.meshes.empty();
        animation_.update(project.root,runtime.assetRevision(),scene.objects,
                          std::min(.1f,std::chrono::duration<float>(now-previous_).count()),eye.position,
                          fieldOfView_,eye.rotation);
        previous_ = now;
        if (animated || !animation_.meshes.empty()) {
            picker_.invalidate();
            snapshot_.tiles = 0;
        }
        Authoring::MeshTarget<Alpha::Engine::Levels::Target, Box> paintTarget{runtime,meshes_,{runtime.draw(),view},frame,tiles};
        std::vector<int> selection;
        auto draw = [&](auto& target, bool pick) -> Status {
            if (!pick) {
                if (auto status=lighting_.prepare(scene.objects,mask); !status) return status;
            }
            return render(
                runtime, view, eye, Camera3D{fieldOfView_}, unsigned(scene.objects.size()),
                [&](unsigned i, bool secondary) -> Mesh {
                    const auto& object = scene.objects[i];
                    if (!object.spatial() || !object.renderable() || (secondary && !object.extraPrimitive()) ||
                        !(object.renderMask() & mask)) return {Role::Camera, {}, 0};
                    auto p = object.placement();
                    const std::string* model = nullptr;
                    if (!secondary && p.model) {
                        const auto levels = object.meshLevels();
                        model = meshes_.lodModel(levels,object.model,p.transform());
                        if (!model) return {Role::Camera, {}, 0};
                    }
                    auto* paint = pick ? nullptr : surface(secondary ? object.extraPrimitive()->material : object.material);
                    if (paint) paintTarget.paints.push_back(paint);
                    if (secondary) return {p.secondary.shape, p.primitiveTransform(), p.secondary.color, paint};
                    return {p.role, p.transform(), p.rgb(), paint, model ? model->c_str() : nullptr};
                },
                target, edit.index, pick, &meshes_, pick ? nullptr : &selection,
                [&](GameMeshRenderer& renderer)->Status {
                    for (const auto& mesh : animation_.meshes) {
                        const auto& object = scene.objects[mesh.object];
                        if (!(object.renderMask() & mask)) continue;
                        const auto pose = object.placement().transform();
                        const auto* paint = pick || mesh.atlas ? nullptr : surface(mesh.material);
                        if (!pick && mesh.atlas) {
                            if (auto s=mesh.bindAtlas(runtime.draw(),renderer); !s) return s;
                            paintTarget.allowTiles=false;
                        } else if (paint) {
                            paintTarget.paints.push_back(paint);
                            renderer.setSurface({.material=paint},{},0xffffff);
                        }
                        unsigned tint = pick ? mesh.object+1 : edit.selected(mesh.object) ? 0xffdfb0 : 0xffffff;
                        const ModelLight light(pose,eye);
                        const auto settings=lighting_.surface(mesh.object);
                        const bool lit=!pick && (lighting_.lights.active() || settings.baked || settings.emissive>0);
                        const auto shade=lighting_.lights.shade(mesh.object+1,pose,eye.position,settings);
                        auto status = renderer.draw(pose,mesh.vertices.data(),mesh.vertices.size(),
                            mesh.indices.data(),mesh.indices.size(),tint,false,false,[&](auto& a,auto& b,auto& c,unsigned base) {
                                if (lit) return shade(a,b,c,base);
                                return pick || paint || mesh.atlas ? base : light(a,b,c,base);
                            });
                        if (paint || mesh.atlas) renderer.setSurface({},{},0xffffff);
                        if (!status) return status;
                    }
                    return {};
                },pick ? nullptr : &lighting_.lights,[&](unsigned i){return lighting_.surface(i);});
        };
        const bool route = !transient && route_.capture(ui, frame, document, !readOnly && !blocked && !transform.dragging());
        const bool pointing = !route && !blocked && ui.hover(frame) && !nav.moving() && !marquee_.active() && !transform.dragging() &&
                              (ui.mouse.pressed || (!ui.mouse.down && !ui.mouse.released));
        bool gizmoHit = false;
        if (!readOnly && !nav.context && transform.gizmoEnabled() && pointing && selected3D() &&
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
        if (!gizmoHit && pointing && (ui.mouse.pressed || nav.context)) {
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
            const bool modified = !nav.context && (ui.gestures.control || ui.gestures.shift);
            auto originalSelection = modified ? edit.selection() : std::vector<int>{};
            if (*hit >= 0 || !modified)
                select(*hit, modified);
            if (!readOnly && !nav.context && wasSelected && !modified && !ui.gestures.twice && !transform.gizmoEnabled() && edit.selected(*hit)) {
                transform.selectAxis(0);
                transform.begin(document, ui.mouse.x, ui.mouse.y);
            }
            if (!nav.context && !wasSelected) marquee_.begin(ui.mouse, *hit, std::move(originalSelection));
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
        if (transform.mode() == TransformTool::Mode::Collider && selected3D() && edit.selected(edit.index))
            TransformTool::collider3D(runtime.draw(), frame, *edit.object(), eye, camera);
        if (!animation_.error().empty())
            ui.text({frame.x+6,frame.y+4,frame.w-12,23},animation_.error(),Palette::error);
        else if (selected3D() && frame.h>=32 && frame.w>=160) {
            for (const auto& mesh : animation_.meshes) {
                if (!mesh.showLod || (mesh.animator!=unsigned(edit.index) && mesh.object!=unsigned(edit.index))) continue;
                using Level = Alpha::Engine::CharacterLod::Level;
                const auto name = mesh.level==Level::Impostor ? "Sprite" : mesh.level==Level::Reduced ? "Reduced" : "Full";
                unsigned triangles{}, vertices{};
                for (const auto& part : animation_.meshes)
                    if (part.animator==mesh.animator) {
                        triangles+=unsigned(part.indices.size()/3);
                        vertices+=unsigned(part.vertices.size());
                    }
                char label[128], detail[36]{};
                if (mesh.atlas) std::snprintf(detail,sizeof(detail),"   View %u/8",mesh.angle+1);
                else if (mesh.transition>0) std::snprintf(detail,sizeof(detail),"   Blend %.0f%%",100.*mesh.transition);
                std::snprintf(label,sizeof(label),"LOD %s   %u tris   %u verts   %u bones   %.1f%% high%s",
                              name,triangles,vertices,mesh.bones,mesh.coverage*100.,detail);
                Box badge{frame.x+6,frame.y+frame.h-28,std::min(frame.w-12,550),22};
                ui.fill(badge,Palette::field);
                ui.text(badge,label,Palette::heading,true);
                break;
            }
        }
        if (!route && !readOnly && transform.gizmoEnabled() && selected3D() && edit.selected(edit.index) &&
            edit.object()->parts.legacyCamera == false)
            TransformTool::draw3D(ui, frame, *edit.object(), eye, camera, transform.mode(), transform.activeAxis());
        if (!transient)
            route_.draw(runtime.draw(), ui, frame, document, eye, camera, snap ? transform.snapMove3D() : .01f,
                        nav.moving() || nav.context);
        return result;
    }
};
}
