#pragma once

#include "../editor/project/NetworkAuthoring.hpp"
#include "../editor/project/ObjectReferences.hpp"
#include <Alpha/Engine/Authoring/SceneProject.hpp>
#include <Alpha/Engine/NetworkComponents.hpp>
#include <span>
#include <unordered_set>

namespace Editor {
using WorldMembers = std::span<const unsigned> (*)(const char*);

namespace project_scene {
using Data = Alpha::Engine::Authoring::SceneProject<Alpha::Engine::Authoring::LevelFormat>;
using Scene = Data::Scene;
using Object = Scene::Object;
using Alpha::Engine::Status;
using Alpha::Engine::fail;
inline constexpr unsigned maxPlayers = 8;

inline unsigned playerPort(const Object& object) {
    const auto* input = NetworkAuthoring::find(object, "PlayerInput");
    if (!input) return maxPlayers;
    for (const auto& field : input->fields) {
        if (field.name != "player") continue;
        unsigned port{};
        return !field.text && Alpha::Engine::Levels::assign(port, field.value) ? port : maxPlayers;
    }
    return 0; // PlayerInput's default when the scene omits the field.
}

inline bool networked(const Object& object) {
    return std::ranges::any_of(object.components, [](const auto& c) {
        return ComponentSource::networkSettings(c.type);
    });
}

inline std::unordered_set<unsigned> streamed(const Scene& scene, WorldMembers members) {
    if (!members) return {};
    const auto ids = members(scene.name.c_str());
    return {ids.begin(), ids.end()};
}
}

// Inspect before preparing the transient Play copy, independently for each scene.
inline bool automaticProjectScene(const project_scene::Scene& scene) {
    return std::ranges::none_of(scene.objects, project_scene::networked);
}

namespace project_scene {
inline Status addPlayers(Scene& scene, unsigned count, WorldMembers members, std::span<const ComponentSource> sources) {
    if (!automaticProjectScene(scene)) return {};
    int root = -1;
    for (int i = 0; i < int(scene.objects.size()); ++i) {
        const auto& object = scene.objects[i];
        if (!NetworkAuthoring::find(object, "PlayerInput")) continue;
        if (root >= 0 || playerPort(object) != 0) return {};
        root = i;
    }
    if (root < 0) return {};
    Scene::Links links;
    if (auto s = links.resolve(scene.objects); !s) return s;
    const auto branch = links.branch(root);
    auto used = streamed(scene, members);
    for (int i : branch)
        if (used.contains(scene.objects[i].id)) return {};
    for (const auto& object : scene.objects) used.insert(object.id);

    // copyBranch preserves Origin layers and places parents before children.
    // Replace its random editor IDs in the same order on every peer.
    unsigned next = 1;
    std::vector<int> ids(scene.objects.size()), moved;
    std::vector<bool> follow(scene.objects.size());
    const auto& player = scene.objects[root];
    const int step = player.spatial() ? 75 : 16;
    const int middle = player.spatial() ? 0 : scene.canvasWidth / 2;
    const int dx = player.x > middle ? -step : step;
    std::unordered_map<int, int> remap;
    for (unsigned slot = 1; slot < count; ++slot) {
        const int copy = scene.copyBranch(root, false);
        if (copy < 0) return fail("Cannot duplicate the PlayerInput branch in " + scene.name);
        moved.clear();
        remap.clear();
        int index = copy;
        for (int i : branch) {
            auto& object = scene.objects[index];
            while (used.contains(next)) ++next;
            if (next > unsigned(std::numeric_limits<int>::max())) return fail("No free scene object IDs");
            object.id = ids[i] = int(next++);
            if (!sources.empty()) remap.emplace(scene.objects[i].id, object.id);
            const int parent = links.parents[i];
            if (i != root) object.parent = ids[parent];
            follow[i] = i == root || (follow[parent] && object.spatial() == scene.objects[parent].spatial());
            if (follow[i]) moved.push_back(index);
            ++index;
        }
        remapObjectReferences(scene, copy, remap, sources);
        scene.move(moved, dx * int(slot), 0);
        auto& components = scene.objects[copy].components;
        auto& input = *std::ranges::find(components, std::string_view("PlayerInput"), &Data::Component::type);
        auto field = std::ranges::find(input.fields, std::string_view("player"), &NetworkAuthoring::Property::name);
        if (field == input.fields.end()) input.fields.push_back({"player", double(slot)});
        else field->value = slot;
    }
    return {};
}

struct Plan {
    int session{-1};
    std::vector<int> transforms;

    Status prepare(const Scene& scene, WorldMembers members) {
        const bool automatic = automaticProjectScene(scene);
        const auto managed = streamed(scene, members);
        bool hasSession{};
        std::vector<int> templates;
        if (!automatic) {
            if (auto s = NetworkAuthoring::validate(scene); !s) return s;
            for (int i = 0; i < int(scene.objects.size()); ++i)
                if (NetworkAuthoring::find(scene.objects[i], "NetworkPrefab")) templates.push_back(i);
        }
        std::vector<int> owners;
        if (!templates.empty()) {
            Scene::Links links;
            if (auto s = links.resolve(scene.objects); !s) return s;
            owners = links.branchOwners(templates);
        }
        for (int i = 0; i < int(scene.objects.size()); ++i) {
            const auto& object = scene.objects[i];
            const bool prototype = !owners.empty() && owners[i] >= 0;
            if (managed.contains(object.id)) {
                if (prototype || networked(object))
                    return fail("Network components require a persistent scene object: " + object.name);
                continue;
            }
            if (prototype) continue;
            if (session < 0) session = i;
            if (automatic) transforms.push_back(i);
            else if (NetworkAuthoring::find(object, "NetworkSession")) hasSession = true;
        }
        if (session < 0) return fail("NetworkSession requires a persistent object in " + scene.name);
        if (hasSession) session = -1;
        // Authored field widths and prefab capacities are checked by SceneReplication
        // when the module binds the concrete component types.
        constexpr auto poseBytes = 3 * sizeof(Alpha::Engine::Vec3);
        if (transforms.size() > Alpha::Engine::NetworkSession::maxBytes / poseBytes)
            return fail("Automatic replication exceeds 32 KiB in " + scene.name + ". Select fields explicitly");
        return {};
    }

    void apply(Scene& scene) const {
        for (int i : transforms) {
            auto& object = scene.objects[i];
            const unsigned player = playerPort(object);
            auto& components = object.components;
            components.reserve(components.size() + 2 + (player < maxPlayers) + (i == session));
            components.push_back({"NetworkIdentity", {}});
            components.push_back({"NetworkTransform", {{"position", 1}, {"rotation", 1}, {"scale", 1}}});
            if (player < maxPlayers)
                components.push_back({"NetworkPrediction", {{"player", double(player + 1)}, {"speed", 1}}});
        }
        if (session >= 0) scene.objects[session].components.push_back({"NetworkSession", {}});
    }
};
}

inline Alpha::Engine::Status preparePlayerSlots(project_scene::Data& project, unsigned count,
                                               WorldMembers members = nullptr, std::span<const ComponentSource> sources = {}) {
    if (!count || count > project_scene::maxPlayers) return Alpha::Engine::fail("Expected 1 to 8 players");
    if (count == 1) return {};
    for (auto& scene : project.scenes)
        if (auto s = project_scene::addPlayers(scene, count, members, sources); !s) return s;
    return {};
}

inline Alpha::Engine::Status prepareProjectScene(project_scene::Data& project, WorldMembers members = nullptr) {
    if (auto s = project.validate(); !s) return s;
    std::vector<project_scene::Plan> plans(project.scenes.size());
    for (std::size_t i = 0; i < plans.size(); ++i)
        if (auto s = plans[i].prepare(project.scenes[i], members); !s) return s;
    for (std::size_t i = 0; i < plans.size(); ++i) plans[i].apply(project.scenes[i]);
    return {};
}
}
