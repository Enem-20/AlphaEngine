#pragma once

#include "ModelImport.hpp"
#include <Alpha/Contracts/Transform.hpp>
#include <cmath>

namespace Alpha::Engine::Authoring {
struct ModelPlacement {
    using Path = std::filesystem::path;
    static std::string nameOf(const ModelImport& imported) {
        auto name = Path(imported.key).stem().string();
        return name.empty() || name.size() > 31 ? "Model" : name;
    }
    template<class Scene> static int add(Scene& scene, const ModelImport& imported, Vec3 position) {
        auto name = nameOf(imported);
        auto coord = [](float v) { return int(std::round(std::clamp(v * 100.f, -100000.f, 100000.f))); };
        int root = -1;
        for (const auto& part : imported.parts) {
            typename Scene::Object obj{root < 0 ? name : part.name, "Model", coord(position.x), coord(position.y),
                       100, 100, "#ffffff", coord(position.z)};
            obj.model = part.mesh;
            obj.material = part.material;
            int index = scene.append(std::move(obj), root);
            if (root < 0) root = index;
        }
        return root;
    }
};
}
