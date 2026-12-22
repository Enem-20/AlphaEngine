#pragma once
#include "Project.hpp"
namespace Editor {
struct SceneEdits {
    Document& document_;
    static Object defaultObject(const Scene& scene, int i) {
        const bool spatial = scene.spatial();
        if (spatial) return {"Cube " + std::to_string(i), "Cube", 0, 0, 100, 100, "#61b2de"};
        return {"Rectangle " + std::to_string(i + 1),
                "Rectangle",
                scene.canvasWidth / 2,
                scene.canvasHeight / 2,
                std::min(scene.canvasWidth, 48),
                std::min(scene.canvasHeight, 24),
                "#58cfb2"};
    }
    int addObject(bool child) {
        auto& edit = document_.edit;
        auto& scene = edit.scene();
        const int parent = child ? edit.index : -1;
        auto obj = defaultObject(scene, int(scene.objects.size()));
        if (parent >= 0) {
            auto& anchor = scene.objects[parent];
            obj.x = std::clamp(anchor.x + (scene.spatial() ? 100 : 24), scene.spatial() ? -100000 : 0,
                               scene.spatial() ? 100000 : scene.canvasWidth);
            obj.y = anchor.y;
            obj.z = anchor.z;
        }
        document_.store(child ? "New child" : "New object");
        return scene.append(std::move(obj), parent);
    }
    Result<bool> reparent(int child, int parent) {
        auto& scene = document_.edit.scene();
        if (!scene.canParent(child, parent)) {
            return fail("Cannot parent an object to itself or its descendant");
        }
        auto& obj = scene.objects[child];
        if (obj.parent == (parent < 0 ? 0 : scene.objects[parent].id)) return false;
        auto next = document_.edit.data;
        next.scenes[document_.edit.page].reparent(child, parent);
        if (auto status = next.validate(validator(document_.catalog)); !status) {
            return fail(status.error());
        }
        document_.store((parent < 0 ? "Unparent " : "Reparent ") + obj.name);
        scene.reparent(child, parent);
        return true;
    }
    bool eraseObject() {
        if (!document_.edit.object() || !document_.edit.scene().canErase(document_.edit.index)) return false;
        document_.store("Delete " + document_.edit.object()->name);
        document_.edit.scene().erase(document_.edit.index);
        return true;
    }

    void newScene(bool add3d) {
        auto& edit = document_.edit;
        auto& scenes = edit.data.scenes;
        document_.store(add3d ? "New 3D scene" : "New 2D scene");
        int i = 1;
        while (std::ranges::find(scenes, "Scene " + std::to_string(i), &Scene::name) != scenes.end()) ++i;
        edit.page = int(scenes.size());
        scenes.push_back({"Scene " + std::to_string(i), {}});
        if (add3d)
            edit.scene().append(
                {"Main Camera", "Camera", 320, 260, 48, 100, "#cccccc", 520, 100, -23, 32, 0});
    }
    bool deleteScene() {
        auto& e = document_.edit;
        if (e.data.scenes.size() <= 1) return false;
        document_.store("Delete scene " + e.scene().name);
        e.data.scenes.erase(e.data.scenes.begin() + e.page);
        e.page = 0;
        return true;
    }
    Result<int> duplicate() {
        auto& e = document_.edit;
        auto* o = e.object();
        if (!o) return -1;
        auto next = e.scene();
        int index = next.duplicate(e.index);
        if (index < 0) {
            return fail("Cannot duplicate invalid hierarchy");
        }
        document_.store("Duplicate " + o->name);
        e.scene() = std::move(next);
        return index;
    }
};
}
