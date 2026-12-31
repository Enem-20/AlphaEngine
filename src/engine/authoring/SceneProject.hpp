#pragma once

#include "AssetPaths.hpp"
#include "CharacterLodFields.hpp"
#include "SceneData.hpp"

namespace Alpha::Engine::Authoring {
template<class Layout>
struct SceneProject {
    using Scene = Authoring::Scene<Layout>;
    using Links = SceneLinks<Layout>;
    using Component = typename Layout::Component;
    std::vector<Scene> scenes;

    Status validate(Status (*check)(const Component&) = nullptr, bool requireCamera = true) const {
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
            for (int i : links.order) {
                const auto& object = scene.objects[i];
                if (object.originNode < 0 || (!object.originNode && !object.originPath.empty()) ||
                    std::ranges::any_of(object.originPath, [](int id) { return id <= 0; }))
                    return fail("Invalid Origin link on " + object.name);
                if (object.origin.empty()) continue;
                if (!originName(object.origin)) return fail("Invalid Origin on " + object.name);
                for (int p = links.parents[i]; p >= 0; p = links.parents[p])
                    if (scene.objects[p].origin == object.origin)
                        return fail("Cyclic Origin: " + object.origin);
            }
            const bool camera = scene.spatial();
            for (const auto& o : scene.objects) {
                const bool spatial = o.spatial();
                if (requireCamera && spatial && !camera) return fail("Missing Camera3D in " + scene.name);
                if (!valid(o.name) || o.rgb() > 0xffffff ||
                    (o.renderable() && (!SceneSchema::renderer(o.rendererType()) ||
                                        spatial == (o.rendererType() == "Rectangle"))) ||
                    (o.rendererType() == "Primitive3D" && o.parts.shape != "Cube" && o.parts.shape != "Pyramid"))
                    return fail("Invalid object in " + scene.name);
                for (float scale : {o.scaleX, o.scaleY, o.scaleZ})
                    if (!(scale >= .0001f && scale <= 10000.f) ||
                        ((!spatial || o.parts.legacyCamera) && scale != 1.f))
                        return fail("Invalid scale on " + o.name);
                if (o.rendererType() == "MeshRenderer" ? !modelPath(o.model) : !o.model.empty())
                    return fail("Invalid model on " + o.name);
                if (!materialPath(o.material) || (!o.renderable() && !o.material.empty()))
                    return fail("Invalid material on " + o.name);
                for (const auto& component : o.components) {
                    if (!SceneSchema::supports(o, component.type)) {
                        const auto need = SceneSchema::prerequisite(component.type);
                        return fail(component.type + " requires " + (need.empty() ? "a 3D object" : std::string(need)) + " on " + o.name);
                    }
                    if (component.type == "CharacterLod" && !characterLodFields(component.fields))
                        return fail("Invalid CharacterLod on " + o.name + ". " + characterLodHint);
                    if (component.type == "MeshLod") {
                        const auto levels = o.modelLevels(component);
                        if (!levels.valid() || (levels.medium && !modelPath(*levels.medium)) ||
                            (levels.distant && !modelPath(*levels.distant)))
                            return fail("Invalid MeshLod distances or model paths on " + o.name);
                    }
                    if (component.type == "CameraView" || component.type == "RenderMask") {
                        const bool view = component.type == "CameraView";
                        for (const auto& field : component.fields) {
                            unsigned value{};
                            if (field.text || !Layout::assign(value, field.value) ||
                                (view ? field.name != "mask" && field.name != "channel" : field.name != "bits") ||
                                std::ranges::count_if(component.fields, [&](const auto& f) {
                                    return f.name == field.name;
                                }) != 1) return fail("Invalid " + component.type + " on " + o.name);
                        }
                    }
                    if (component.type == "Primitive3D" && o.rendererType() == "MeshRenderer") {
                        ScenePrimitive shape;
                        if (&component != o.extraPrimitive() || !materialPath(component.material) ||
                            !SceneComposition<Layout>::read(shape, component) ||
                            (shape.parts.shape != "Cube" && shape.parts.shape != "Pyramid") ||
                            o.parseColor(shape.color) > 0xffffff)
                            return fail("Invalid Primitive3D on " + o.name);
                        for (auto dimension : {shape.width, shape.height, shape.depth})
                            if (dimension < 1 || dimension > 10000) return fail("Invalid primitive size on " + o.name);
                        continue;
                    }
                    if (!spatial && (component.type=="Light3D" || component.type=="Surface3D" ||
                                     component.type=="ReflectionProbe3D"))
                        return fail(component.type+" requires a 3D object");
                    if (component.type == "Camera3D" && !o.spatial())
                        return fail("Camera3D requires a 3D object");
                    if (!materialPath(component.material) ||
                        (!component.material.empty() && !component.type.starts_with("UI/")))
                        return fail("Invalid UI material on " + o.name);
                    if (SceneSchema::transform(component.type) || SceneSchema::renderer(component.type) ||
                        component.type.empty() || component.type.contains('\0') ||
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
                    if ((o.parts.legacyCamera && !Camera3D::validFov(o.width)) ||
                        (o.hasCamera() && !Camera3D::validFov(o.cameraFov())))
                        return fail("FOV must be 1 to 179 degrees");
                    continue;
                }
                if (o.rz < -360 || o.rz > 360 || o.x < 0 || o.x > scene.canvasWidth || o.y < 0 || o.y > scene.canvasHeight || o.width < 1 || o.width > scene.canvasWidth ||
                    o.height < 1 || o.height > scene.canvasHeight)
                    return fail("Invalid object in " + scene.name + " / " + o.name);
            }
        }
        return {};
    }
};
}
