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
    Result<bool> reparent(const std::vector<int>& objects, int parent) {
        auto& edit = document_.edit;
        auto& scene = edit.scene();
        if (parent < -1 || parent >= int(scene.objects.size()))
            return fail("Invalid parent");
        Links links;
        if (auto status = links.resolve(scene.objects); !status)
            return fail(status.error());
        std::vector<int> candidates;
        for (int child : objects) {
            if (child < 0 || child >= int(scene.objects.size()))
                return fail("Invalid object");
            if (std::ranges::find(candidates, child) == candidates.end())
                candidates.push_back(child);
        }
        std::vector<int> roots;
        for (int child : candidates) {
            bool nested = false;
            for (int ancestor = links.parents[child]; ancestor >= 0; ancestor = links.parents[ancestor])
                nested |= std::ranges::find(candidates, ancestor) != candidates.end();
            if (!nested)
                roots.push_back(child);
        }
        std::erase_if(roots, [&](int child) {
            return scene.objects[child].parent == (parent < 0 ? 0 : scene.objects[parent].id);
        });
        if (roots.empty())
            return false;
        auto next = edit.data;
        for (int child : roots) {
            if (!scene.canParent(child, parent))
                return fail("Cannot parent an object to itself or its descendant");
            next.scenes[edit.page].reparent(child, parent);
        }
        if (auto status = next.validate(validator(document_.catalog)); !status)
            return fail(status.error());
        const auto label = "Reparent " + std::to_string(roots.size()) + " objects";
        document_.store(label);
        for (int child : roots)
            scene.reparent(child, parent);
        return !roots.empty();
    }
    bool eraseObject() {
        auto& edit = document_.edit;
        auto& scene = edit.scene();
        auto selected = edit.selection();
        if (selected.empty())
            return false;
        const int cameras = int(std::ranges::count(scene.objects, std::string_view("Camera"), &Object::role));
        const int removedCameras = int(std::ranges::count_if(selected, [&](int i) {
            return scene.objects[i].role == "Camera";
        }));
        if (removedCameras && removedCameras >= cameras)
            return false;
        document_.store("Delete " + std::to_string(selected.size()) + " objects");
        std::vector<int> ids;
        ids.reserve(selected.size());
        for (int i : selected)
            ids.push_back(scene.objects[i].id);
        for (int id : ids) {
            const int index = scene.indexOf(id);
            if (index >= 0)
                scene.erase(index);
        }
        edit.select({}, -1);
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
        auto next = e.scene();
        auto selected = e.selection();
        if (selected.empty()) return -1;
        Links links;
        if (auto status = links.resolve(next.objects); !status)
            return fail("Cannot duplicate invalid hierarchy: " + status.error());
        std::vector<int> roots;
        for (int item : selected) {
            bool nested = false;
            for (int parent = links.parents[item]; parent >= 0; parent = links.parents[parent])
                nested |= std::ranges::find(selected, parent) != selected.end();
            if (!nested)
                roots.push_back(item);
        }
        std::vector<int> copies;
        for (int root : roots) {
            const int index = next.duplicate(root);
            if (index < 0)
                return fail("Cannot duplicate invalid hierarchy");
            copies.push_back(index);
        }
        if (copies.empty())
            return -1;
        document_.store("Duplicate " + std::to_string(copies.size()) + " objects");
        e.scene() = std::move(next);
        const int active = copies.back();
        e.select(std::move(copies), active);
        return active;
    }
};
}
