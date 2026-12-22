#pragma once

#include "AssetPaths.hpp"
#include "SceneData.hpp"

namespace Alpha::Engine::Authoring {
template<class Layout>
struct SceneProject {
    using Scene = Authoring::Scene<Layout>;
    using Links = SceneLinks<Layout>;
    using Component = typename Layout::Component;
    std::vector<Scene> scenes;

    Status validate(Status (*check)(const Component&) = nullptr) const {
        auto valid = [](const std::string& s) { return !s.empty() && s.size() <= 31 && !s.contains('\0'); };
        if (scenes.empty())
            return fail("Expected a scene");
        for (const auto& scene : scenes) {
            if (!valid(scene.name) || std::ranges::count(scenes, scene.name, &Scene::name) > 1)
                return fail("Invalid or duplicate scene name");
            if (scene.canvasWidth < 1 || scene.canvasHeight < 1)
                return fail("Invalid canvas dimensions");
            Links links;
            if (auto result = links.resolve(scene.objects); !result)
                return result;
            if ((!scene.unitAlias.empty() && scene.unitAlias != "m" && scene.unitAlias != "ft") ||
                !(scene.unitScale >= .0001 && scene.unitScale <= 10000))
                return fail("Invalid unit settings");
            std::vector<bool> linked(scene.objects.size());
            for (int i : links.order) {
                const auto& object = scene.objects[i];
                const bool inherited = links.parents[i] >= 0 && linked[links.parents[i]];
                if (!object.origin.empty() && (!originName(object.origin) || inherited))
                    return fail("Invalid or nested Origin on " + object.name);
                linked[i] = inherited || !object.origin.empty();
            }
            const bool spatial = scene.spatial();
            for (const auto& o : scene.objects) {
                if (!valid(o.name) || o.rgb() > 0xffffff || spatial != o.spatial())
                    return fail("Invalid object in " + scene.name);
                for (float scale : {o.scaleX, o.scaleY, o.scaleZ})
                    if (!(scale >= .0001f && scale <= 10000.f) ||
                        ((!spatial || o.role == "Camera") && scale != 1.f))
                        return fail("Invalid scale on " + o.name);
                if (o.role == "Model" ? !modelPath(o.model) : !o.model.empty())
                    return fail("Invalid model on " + o.name);
                if (!materialPath(o.material) || (o.role == "Camera" && !o.material.empty()))
                    return fail("Invalid material on " + o.name);
                for (const auto& component : o.components) {
                    if (component.type == "Camera3D" && o.role != "Camera")
                        return fail("Camera3D requires a camera object");
                    if (!materialPath(component.material) ||
                        (!component.material.empty() && !component.type.starts_with("UI/")))
                        return fail("Invalid UI material on " + o.name);
                    if (component.type.contains('\0') ||
                        std::ranges::count(o.components, component.type,
                                           &Component::type) != 1)
                        return fail("Invalid or duplicate component in " + o.name);
                    if (check) {
                        if (auto status = check(component); !status)
                            return fail(o.name + " / " + component.type + " - " + status.error());
                    }
                }
                if (spatial) {
                    for (int v : {o.x, o.y, o.z})
                        if (v < -100000 || v > 100000)
                            return fail("Position outside supported range");
                    for (int v : {o.rx, o.ry, o.rz})
                        if (v < -360 || v > 360)
                            return fail("Expected -360 to 360 degrees");
                    for (int v : {o.width, o.height, o.depth})
                        if (v < 1 || v > 10000)
                            return fail("Expected size from 0.01 to 100 units");
                    if (o.role == "Camera" && o.width > 179)
                        return fail("FOV must be 1 to 179 degrees");
                    continue;
                }
                if (o.rz < -360 || o.rz > 360 || o.x < 0 || o.x > scene.canvasWidth || o.y < 0 || o.y > scene.canvasHeight || o.width < 1 || o.width > scene.canvasWidth ||
                    o.height < 1 || o.height > scene.canvasHeight)
                    return fail("Invalid object in " + scene.name + " / " + o.name);
                if (o.role != "Rectangle")
                    return fail("Invalid role");
            }
        }
        return {};
    }
};
}
