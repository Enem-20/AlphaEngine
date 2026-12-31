#pragma once

#include "AssetInput.hpp"
#include "SceneFiles.hpp"
#include "SceneProject.hpp"
#include <unordered_set>

namespace Alpha::Engine::Authoring {
// The importer owns the JSON file. Play reads it once and keeps only the
// decoded additions alive while placements borrow their strings and fields.
template<class Layout>
class SceneAdditions {
    using Object = SceneObject<Layout>;
    using Project = SceneProject<Layout>;
    using Check = Status (*)(const typename Layout::Component&);
    Project generated_;

public:
    Status validate(Check check) const {
        return generated_.scenes.empty() ? Status{} : generated_.validate(check, false);
    }
    std::span<const Object> forScene(std::string_view name) const {
        for (const auto& scene : generated_.scenes)
            if (scene.name == name) return scene.objects;
        return {};
    }
    Status load(const Project& project, const std::filesystem::path& path, Check check) {
        generated_.scenes.clear();
        if (path.empty()) return {};
        std::error_code ec;
        if (!std::filesystem::exists(path, ec) && !ec) return {};
        auto bytes = assetBytes(path, 16u << 20);
        if (!bytes) return fail("Cannot read scene additions / " + bytes.error());
        auto data = Alpha::Json::Codec{}.parse(*bytes);
        if (!data) return fail("Invalid scene additions / " + data.error());
        auto* groups = data->getIf<Alpha::Json::Object>();
        if (!groups || groups->size() > project.scenes.size()) return fail("Invalid generated scene list");
        Project next;
        for (auto& [name, value] : *groups) {
            auto* list = value.getIf<Alpha::Json::Array>();
            auto scene = std::ranges::find(project.scenes, name, &Scene<Layout>::name);
            if (!list || scene == project.scenes.end()) return fail("Invalid generated scene / " + name);
            if (!scene->spatial()) return fail("Generated meshes require a 3D camera in " + name);
            std::unordered_set<int> ids;
            for (const auto& item : scene->objects) ids.insert(item.id);
            auto& additions = next.scenes.emplace_back();
            additions.name = name;
            additions.objects.reserve(list->size());
            for (auto& item : *list) {
                if (auto status = SceneFiles::normalizeObject(item); !status) return status;
                auto object = fromValue<Object>(item);
                if (!object) return fail("Invalid generated object in " + name + " / " + object.error());
                const auto& parts=object->components;
                const bool mesh=parts.size()==1 && parts.front().type=="MeshCollider3D";
                const bool box=parts.size()==2 && parts[0].type=="RigidBody3D" && parts[1].type=="ColliderSize" &&
                               object->bits("RigidBody3D","fixed",0)==1;
                if (object->parent || !object->origin.empty() || object->originNode || object->model.empty() ||
                    (!parts.empty() && !mesh && !box))
                    return fail("Expected an unparented generated mesh in " + name);
                if (!ids.insert(object->id).second) return fail("Duplicate generated object ID in " + name);
                additions.objects.push_back(std::move(*object));
            }
        }
        if (!next.scenes.empty())
            if (auto status = next.validate(check, false); !status) return status;
        generated_ = std::move(next);
        return {};
    }
};
} // namespace Alpha::Engine::Authoring
