#pragma once

#include "Project.hpp"
#include "PreviewTiles.hpp"
#include "SceneNavigation.hpp"
#include "SceneSnapshot.hpp"
#include <cmath>

namespace Editor {
class SceneView {
    struct Picker {
        int x, y, hit{-1};
        Status batch(auto&& emit) { return emit(); }
        bool submit(const DrawCommand& triangle) {
            int positive = 0, negative = 0;
            for (int i = 0; i < 3; ++i) {
                auto a = triangle.points[i], b = triangle.points[(i + 1) % 3];
                int edge = (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
                positive += edge > 0;
                negative += edge < 0;
            }
            if (!positive || !negative) hit = int(triangle.color) - 1;
            return true;
        }
    };
    struct Target {
        Runtime& runtime;
        GameMeshRenderer& meshes;
        Gameplay::Layout::Target direct;
        Box box;
        PreviewTiles& tiles;
        std::vector<const Material*> paints{};
        bool tiled{};
        Status batch(auto&& emit) {
            tiled = meshes.size() >= PreviewTiles::threshold && tiles.begin(box) &&
                    std::ranges::all_of(paints,[&](auto* paint) { return tiles.include(runtime,paint); });
            if (!tiled) {
                tiles.clear();
                return direct.batch(emit);
            }
            if (auto status = emit(); !status) return status;
            return tiles.present(runtime.draw(),box);
        }
        bool submit(const DrawCommand& command) {
            return tiled ? tiles.submit(command) : direct.submit(command);
        }
    };
    SceneSnapshot snapshot_;
    GameMeshRenderer meshes_;
    SceneCamera camera_;

  public:
    SceneCamera& camera() { return camera_; }
    void reset() { camera_.reset(); snapshot_.tiles=0; }
    void release() {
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
    Status draw(Runtime& runtime, Surface& ui, Gameplay::Layout::View view, Selection& edit,
                const Navigation& nav, PreviewTiles& tiles, auto&& surface) {
        using namespace Gameplay::Layout;
        auto& scene = edit.scene();
        auto& camera = scene.objects[scene.camera()];
        Box frame{view.x, view.y, int(view.width), int(view.height)};
        auto update = [&](const Navigation& input) {
            const auto* item = edit.object();
            if (input.focus && item && item->role == "Model") {
                auto model = runtime.resources().load<Model>(item->model);
                if (model && !(**model).vertices.empty()) {
                    auto pose = item->placement().transform();
                    const Basis basis(pose.rotation);
                    const auto& vertices = (**model).vertices;
                    auto point = [&](const auto& v) {
                        return basis.shift(pose.position, v.x * pose.scale.x, v.y * pose.scale.y,
                                           v.z * pose.scale.z);
                    };
                    auto low = point(vertices.front()), high = low;
                    for (const auto& v : vertices) {
                        auto q = point(v);
                        low = {std::min(q.x, low.x), std::min(q.y, low.y), std::min(q.z, low.z)};
                        high = {std::max(q.x, high.x), std::max(q.y, high.y), std::max(q.z, high.z)};
                    }
                    Transform bounds{
                        .position = {(low.x + high.x) * .5f, (low.y + high.y) * .5f, (low.z + high.z) * .5f},
                        .scale = {high.x - low.x, high.y - low.y, high.z - low.z}};
                    return camera_.update(camera, item, frame, input, &bounds);
                }
            }
            return camera_.update(camera, item, frame, input);
        };
        auto eye = update(nav);
        Target paintTarget{runtime,meshes_,{runtime.draw(),view},frame,tiles};
        auto draw = [&](auto& target, bool pick) {
            return render(
                runtime, view, eye, Camera3D{float(camera.width)}, unsigned(scene.objects.size()),
                [&](unsigned i) -> Mesh {
                    auto p = scene.objects[i].placement();
                    auto* paint = pick ? nullptr : surface(scene.objects[i].material);
                    if (paint) paintTarget.paints.push_back(paint);
                    return {p.role, p.transform(), scene.objects[i].rgb(), paint, p.model};
                },
                target, edit.index, pick, &meshes_);
        };
        if (ui.click(frame) && !nav.moving()) {
            Picker pick{int(ui.mouse.x) - view.x, int(ui.mouse.y) - view.y};
            if (auto status = draw(pick, true); !status) return status;
            edit.index = pick.hit;
            if (ui.gestures.twice && edit.object()) eye = update({.focus = true});
        }
        if (snapshot_.matches(edit,frame,eye,runtime.assetRevision(),tiles.revision()))
            return tiles.present(runtime.draw(),frame);
        snapshot_.tiles = 0;
        auto result = draw(paintTarget, false);
        if (result && paintTarget.tiled)
            snapshot_.remember(edit,frame,eye,runtime.assetRevision(),tiles.revision());
        return result;
    }
};
}
