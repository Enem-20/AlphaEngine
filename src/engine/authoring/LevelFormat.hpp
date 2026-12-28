#pragma once

#include <Alpha/Engine/Levels/Geometry.hpp>
#include <Alpha/Engine/Levels/SpriteClip.hpp>

namespace Alpha::Engine::Authoring {
struct LevelFormat {
    using Component = Levels::Component;
    using Role = Levels::Role;
    using Placement = Levels::Placement;
    using Level = Levels::Level;
    using View = Levels::View;
    using CameraSelection = Levels::CameraSelection;
    using SpriteClip = Levels::SpriteClip;
    static bool assign(auto& result, double value) { return Levels::assign(result, value); }
    static bool hierarchyOrder(int n, auto parent, auto& marks, auto& order) {
        return Levels::hierarchyOrder(n, parent, marks, order);
    }
    static bool same(const Transform& a, const Transform& b) { return Levels::same(a,b); }
    static void follow(Transform& pose, const Transform& a, const Transform& b) { Levels::follow(pose,a,b); }
};
}
