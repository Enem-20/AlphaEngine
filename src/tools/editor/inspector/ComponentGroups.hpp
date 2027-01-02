#pragma once

#include "PlayApi.hpp"
#include <algorithm>
#include <array>
#include <map>
#include <span>
#include <string_view>

namespace Editor {
// Editor-only categories. Keep project-defined names distinct from engine
// types and leave the flat module catalogue and scene order intact.
struct ComponentGroups {
    enum Group : unsigned char {
        All, Project, Rendering, Models, Cameras, Animation, Audio, Physics,
        Dynamics, Characters, Navigation, Network, Performance, Scripts, Screens
    };
    static constexpr auto labels = std::to_array<std::string_view>({
        "All groups", "Project", "Rendering", "Models", "Cameras", "Animation", "Audio", "Physics",
        "Dynamics", "Characters", "AI & Nav", "Network", "Performance", "Lua", "UI"
    });
    static_assert(labels.size() == Screens + 1);

    static constexpr Group of(std::string_view type) {
        if (type.starts_with("Lua/")) return Scripts;
        if (type.starts_with("UI/")) return Screens;
        if (type == "MeshRenderer") return Models;
        if (ComponentSource::networkSettings(type)) return Network;
        if (type == "Camera3D" || type == "CameraRig3D" || type == "CameraShot3D" ||
            type == "CameraZone3D" || type == "CameraView" || type == "SplitScreen") return Cameras;
        if (type == "AudioSource" || type == "AudioListener" || type == "AudioWall") return Audio;
        if (type == "Animator" || type == "MotionLink" || type == "SkinnedMeshRenderer") return Animation;
        if (type == "CharacterController3D" || type == "CharacterMotor" || type == "CharacterLocomotion" ||
            type == "CharacterLod") return Characters;
        if (type == "Npc" || type == "Patrol" || type == "NpcTarget" ||
            type == "NavLink" || type == "NavObstacle") return Navigation;
        if (type == "RigidBody2D" || type == "RigidBody3D" || type == "Joint2D" || type == "Joint3D" ||
            type == "MeshCollider3D" || type == "ConvexCollider3D" || type == "ColliderSize" ||
            type == "ContinuousCollision") return Physics;
        if (type == "Vehicle3D" || type == "VehicleWheel3D" || type == "Ragdoll3D" || type == "RagdollBone3D" ||
            type == "Destructible3D" || type == "FracturePiece3D") return Dynamics;
        if (type == "Rectangle" || type == "Primitive3D" || type == "RenderQuality" || type == "MeshLod" ||
            type == "RenderMask" || type == "RenderLayer" || type == "RenderTexture" || type == "Light3D" ||
            type == "Surface3D" || type == "ReflectionProbe3D") return Rendering;
        if (type == "AdaptiveUpdate") return Performance;
        return Project;
    }

    std::array<int, labels.size()> counts{};
    int distinct{};

    void add(Group group) {
        if (!counts[group]++) ++distinct;
        ++counts[All];
    }
};

// Project labels have their own namespace, so e.g. a game's "Physics"
// never changes the membership of the built-in Physics group.
class ProjectGroups {
    std::map<std::string, unsigned, std::less<>> byType_;

  public:
    static constexpr unsigned all = 0, other = 1;
    std::vector<std::string> labels;
    std::vector<int> counts;
    int distinct{};

    void bind(std::span<const ComponentSource> sources) {
        byType_.clear();
        labels = {"All project", "Other"};
        for (const auto& source : sources) {
            if (source.editorGroup.empty() || ComponentGroups::of(source.value.type) != ComponentGroups::Project)
                continue;
            if (source.editorGroup != labels[other]) labels.push_back(source.editorGroup);
        }
        auto first = labels.begin() + 2;
        std::sort(first, labels.end());
        labels.erase(std::unique(first, labels.end()), labels.end());
        for (const auto& source : sources) {
            if (source.editorGroup.empty() || ComponentGroups::of(source.value.type) != ComponentGroups::Project)
                continue;
            byType_.emplace(source.value.type,
                unsigned(std::ranges::find(labels.begin() + 1, labels.end(), source.editorGroup) - labels.begin()));
        }
        counts.resize(labels.size());
        clearCounts();
    }
    bool enabled() const { return !byType_.empty(); }
    unsigned section(std::string_view type) const {
        auto it = byType_.find(type);
        return it == byType_.end() ? other : it->second;
    }
    void clearCounts() {
        std::ranges::fill(counts, 0);
        distinct = 0;
    }
    void add(unsigned index) {
        if (!counts[index]++) ++distinct;
        ++counts[all];
    }
};
}
