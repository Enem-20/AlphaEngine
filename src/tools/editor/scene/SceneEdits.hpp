#pragma once
#include "ObjectReferences.hpp"
#include "Project.hpp"
namespace Editor {
struct SceneEdits {
    Document& document_;
    int rootIndex{-1}, hiddenId{-1};
    bool protectedSelection() const {
        return rootIndex >= 0 && document_.edit.selected(rootIndex);
    }
    static Object camera() {
        Object result{"Main Camera", "Empty3D", 320, 260, 100, 100, "#ffffff", 520, 100, -23, 32, 0};
        result.components.push_back({"Camera3D", {{"verticalFov", 48}, {"priority", 0}}});
        return result;
    }
    static void ensureCamera(Scene& scene) {
        if (!scene.spatial()) scene.append(camera());
    }
    static Object defaultObject(const Scene& scene, int i, std::optional<bool> space = {}) {
        const bool spatial = space ? *space : scene.spatial();
        if (spatial) return {"Cube " + std::to_string(i), "Cube", 0, 0, 100, 100, "#61b2de"};
        return {"Rectangle " + std::to_string(i + 1),
                "Rectangle",
                scene.canvasWidth / 2,
                scene.canvasHeight / 2,
                std::min(scene.canvasWidth, 48),
                std::min(scene.canvasHeight, 24),
                "#58cfb2"};
    }
    int addObject(bool child, std::optional<bool> empty = {}) {
        auto& edit = document_.edit;
        auto& scene = edit.scene();
        const int parent = child && edit.object() ? edit.index : rootIndex;
        const bool spatial = empty ? *empty : parent >= 0 ? scene.objects[parent].spatial() : scene.spatial();
        auto obj = defaultObject(scene, int(scene.objects.size()), spatial);
        if (empty) {
            obj.name = spatial ? "Entity 3D" : "Entity 2D";
            obj.selectRenderer("");
            obj.width = obj.height = spatial ? 100 : 1;
            obj.color = "#ffffff";
        }
        if (parent >= 0 && scene.objects[parent].spatial() == spatial) {
            auto& anchor = scene.objects[parent];
            obj.x = std::clamp(anchor.x + (spatial ? 100 : 24), spatial ? -100000 : 0,
                               spatial ? 100000 : scene.canvasWidth);
            obj.y = anchor.y;
            obj.z = anchor.z;
        }
        document_.store(child ? "New child" : "New object");
        if (spatial && rootIndex < 0) ensureCamera(scene);
        return scene.append(std::move(obj), parent);
    }
    Result<bool> reparent(int child, int parent) {
        return reparent(std::vector<int>{child}, parent);
    }
    Result<bool> reparent(const std::vector<int>& objects, int parent) {
        auto& edit = document_.edit;
        auto& scene = edit.scene();
        if (parent == -1) parent = rootIndex;
        if (parent < -1 || parent >= int(scene.objects.size()))
            return fail("Invalid parent");
        if ((parent >= 0 && scene.objects[parent].id == hiddenId) ||
            (rootIndex >= 0 && std::ranges::contains(objects, rootIndex)))
            return fail("Keep objects under the Origin root");
        Links links;
        if (auto status = links.resolve(scene.objects); !status)
            return fail(status.error());
        for (int child : objects)
            if (child < 0 || child >= int(scene.objects.size()) || scene.objects[child].id == hiddenId)
                return fail("Invalid object");
        auto roots = links.roots(objects);
        std::erase_if(roots, [&](int child) {
            return scene.objects[child].parent == (parent < 0 ? 0 : scene.objects[parent].id);
        });
        if (roots.empty())
            return false;
        for (int child : roots)
            if (!links.accepts(child, parent))
                return fail("Cannot parent an object to itself or its descendant");
        auto next = edit.data;
        next.scenes[edit.page].reparent(links, roots, parent);
        if (auto status = next.validate(validator(document_.catalog), rootIndex < 0); !status)
            return fail(status.error());
        const auto label = roots.size() == 1 ? (parent < 0 ? "Unparent " : "Reparent ") + scene.objects[roots.front()].name
                                             : "Reparent " + std::to_string(roots.size()) + " objects";
        document_.store(label);
        scene = std::move(next.scenes[edit.page]);
        return true;
    }
    bool eraseObject() {
        if (protectedSelection()) return false;
        auto& edit = document_.edit;
        auto& scene = edit.scene();
        auto selected = edit.selection();
        if (selected.empty() || !scene.canErase(selected)) return false;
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
        if (add3d) ensureCamera(edit.scene());
    }
    bool deleteScene() {
        auto& e = document_.edit;
        if (e.data.scenes.size() <= 1) return false;
        document_.store("Delete scene " + e.scene().name);
        e.data.scenes.erase(e.data.scenes.begin() + e.page);
        e.page = 0;
        return true;
    }
    Result<int> duplicate(const Object* placement = nullptr, std::span<const ComponentSource> sources = {}) {
        if (protectedSelection()) return fail("Cannot duplicate the Origin root");
        auto& e = document_.edit;
        auto next = e.scene();
        auto selected = e.selection();
        if (selected.empty()) return -1;
        Links links;
        if (auto status = links.resolve(next.objects); !status)
            return fail("Cannot duplicate invalid hierarchy: " + status.error());
        std::vector<int> copies;
        std::unordered_map<int, int> copiedIds;
        const bool references = std::ranges::any_of(sources, [](const auto& s) { return !s.objectReferences.empty(); });
        int pivot = -1;
        const auto* anchor = e.object();
        if (placement && (!anchor || placement->spatial() != anchor->spatial()))
            return fail("Select an object in the viewport");
        for (int root : links.roots(selected)) {
            if (placement && next.objects[root].spatial() != anchor->spatial())
                return fail("Select objects in the same coordinate space");
            const int index = next.copyBranch(root, !placement, references ? &copiedIds : nullptr);
            if (index < 0)
                return fail("Cannot duplicate invalid hierarchy");
            if (root == e.index) pivot = index;
            copies.push_back(index);
        }
        if (copies.empty())
            return -1;
        remapObjectReferences(next, e.scene().objects.size(), copiedIds, sources);
        if (placement) {
            // Apply the same translation to each copied branch. A 2D overlay
            // attached to a 3D parent (and vice versa) has its own space.
            Links tree;
            if (auto ok = tree.resolve(next.objects); !ok) return fail(ok.error());
            std::vector<bool> moving(next.objects.size());
            for (int i : copies) moving[i] = true;
            for (int i : tree.order) {
                auto& item = next.objects[i];
                const int parent = tree.parents[i];
                if (!moving[i] && (parent < 0 || !moving[parent] || item.spatial() != anchor->spatial())) continue;
                moving[i] = true;
                item.x += placement->x - anchor->x;
                item.y += placement->y - anchor->y;
                if (item.spatial()) item.z += placement->z - anchor->z;
            }
            auto candidate = e.data;
            candidate.scenes[e.page] = std::move(next);
            if (auto ok = candidate.validate(validator(document_.catalog), rootIndex < 0); !ok) return fail(ok.error());
            next = std::move(candidate.scenes[e.page]);
        }
        document_.store(placement ? "Duplicate at cursor" : "Duplicate " + std::to_string(copies.size()) + " objects");
        e.scene() = std::move(next);
        const int active = placement && pivot >= 0 ? pivot : copies.back();
        e.select(std::move(copies), active);
        return active;
    }
};
}
