#pragma once

#include "Project.hpp"
#include <cmath>

namespace Editor {
struct LiveInspector {
    Object value;

    LiveInspector(const Object& source, GameObject& object)
        : value{source.name, source.role, source.x, source.y, source.width, source.height,
                source.color, source.z, source.depth} {
        if (auto* mesh = object.getComponent<MeshRenderer>()) value.model = mesh->model.path;
        if (auto* material = object.getComponent<Material>())
            value.material = material->source;
        auto t = object.transform();
        const bool spatial = source.spatial();
        const float unit = spatial ? 100.f : 1.f;
        value.x = std::lround(t.position.x * unit);
        value.y = std::lround(t.position.y * unit);
        value.z = std::lround(t.position.z * unit);
        value.rx = std::lround(t.rotation.x);
        value.ry = std::lround(t.rotation.y);
        value.rz = std::lround(t.rotation.z);
        if (spatial && source.role != "Camera") {
            value.scaleX = t.scale.x / (source.width * .01f);
            value.scaleY = t.scale.y / (source.height * .01f);
            value.scaleZ = t.scale.z / (source.depth * .01f);
        }
    }
};
}
