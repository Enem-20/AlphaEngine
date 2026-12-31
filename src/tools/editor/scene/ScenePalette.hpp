#pragma once
#include "HierarchyAction.hpp"
#include "SceneEdits.hpp"
#include <Alpha/Engine/LightingFields.hpp>

namespace Editor {
struct ScenePalette {
    using Action = HierarchyAction;

    static Object light(std::string name, std::string type, auto defaults) {
        Object object{std::move(name), "Empty3D", 0, 0, 100, 100, "#ffffff"};
        auto& component = object.components.emplace_back(std::move(type));
        lightFields(defaults, [&](std::string_view key, auto& value) {
            component.fields.push_back({std::string(key), double(value)});
        });
        return object;
    }

    static Object create(Action item) {
        if (item == Action::PointLight)
            return light("Point Light", "Light3D", Light3D{.kind = Light3D::Point});
        if (item == Action::ReflectionProbe)
            return light("Reflection Probe", "ReflectionProbe3D", ReflectionProbe3D{});
        return {"Pyramid", "Pyramid", 0, 0, 100, 100, "#61b2de"};
    }

    static Result<int> insert(SceneEdits& edits, Object object) {
        auto& doc = edits.document_;
        auto& edit = doc.edit;
        auto next = edit.data;
        auto& scene = next.scenes[edit.page];
        // Validate the full candidate, including the preview camera and
        // the active project's component catalogue, before creating history.
        if (edits.rootIndex < 0) SceneEdits::ensureCamera(scene);
        const int index = scene.append(std::move(object), edits.rootIndex);
        if (auto ok = next.validate(validator(doc.catalog), edits.rootIndex < 0); !ok) return fail(ok.error());
        doc.store("Place " + scene.objects[index].name);
        edit.scene() = std::move(scene);
        return index;
    }
};
}
