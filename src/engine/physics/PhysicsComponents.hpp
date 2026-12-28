#pragma once

#include <cmath>

namespace Alpha::Engine::Physics {

// Both shapes use the owner's MeshRenderer or indexed Drawable in local space.
// They provide their own static/kinematic collision surface without a box proxy.
struct MeshCollider3D {
    static constexpr auto type = "Alpha.MeshCollider3D.v1";
    bool twoSided{true};
    float friction{.3f}, restitution{};
    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("twoSided", v.twoSided);
        visit("friction", v.friction);
        visit("restitution", v.restitution);
    }
    bool valid() const { return friction >= 0 && friction <= 10 && restitution >= 0 && restitution <= 1; }
};

struct ConvexCollider3D {
    static constexpr auto type = "Alpha.ConvexCollider3D.v1";
    float friction{.3f}, restitution{};
    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("friction", v.friction);
        visit("restitution", v.restitution);
    }
    bool valid() const { return friction >= 0 && friction <= 10 && restitution >= 0 && restitution <= 1; }
};

// Sweep a body between its actual fixed-step endpoints. A zero radius keeps
// the collider shape. A positive radius selects a sphere/disc. Units match scene coordinates.
struct ContinuousCollision {
    static constexpr auto type = "Alpha.ContinuousCollision.v1";
    float radius{}, skin{.001f};
    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("radius", v.radius);
        visit("skin", v.skin);
    }
    bool valid() const { return radius >= 0 && skin >= 0 && std::isfinite(radius) && std::isfinite(skin); }
};

template<unsigned D> struct Joint {
    static_assert(D == 2 || D == 3);
    static constexpr auto type = D == 2 ? "Alpha.Joint2D.v1" : "Alpha.Joint3D.v1";
    enum Kind : int { Distance, Spring, Hinge, Fixed };
    int kind{Distance}, connected{-1}; // -1 is a world anchor, otherwise a positive scene object ID
    float anchorX{}, anchorY{}, anchorZ{};
    float targetX{}, targetY{}, targetZ{};
    float length{1}, stiffness{40}, damping{4};
    int axis{2}; // X/Y/Z axis of the other frame
    float minimum{-180}, maximum{180}, motorSpeed{};
    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("kind", v.kind);
        visit("connected", v.connected);
        visit("anchorX", v.anchorX);
        visit("anchorY", v.anchorY);
        if constexpr (D == 3) visit("anchorZ", v.anchorZ);
        visit("targetX", v.targetX);
        visit("targetY", v.targetY);
        if constexpr (D == 3) visit("targetZ", v.targetZ);
        visit("length", v.length);
        visit("stiffness", v.stiffness);
        visit("damping", v.damping);
        if constexpr (D == 3) visit("axis", v.axis);
        visit("minimum", v.minimum);
        visit("maximum", v.maximum);
        visit("motorSpeed", v.motorSpeed);
    }
    static constexpr void editorChoices(auto choice) {
        choice("kind", 0, "Distance");
        choice("kind", 1, "Spring");
        choice("kind", 2, "Hinge");
        choice("kind", 3, "Fixed");
        if constexpr (D == 3) {
            choice("axis", 0, "X");
            choice("axis", 1, "Y");
            choice("axis", 2, "Z");
        }
    }
    bool valid() const {
        return kind >= Distance && kind <= Fixed && (connected == -1 || connected > 0) && axis >= 0 && axis <= 2 &&
               minimum >= -180 && maximum <= 180 && minimum <= maximum && std::isfinite(motorSpeed) && length >= 0 &&
               std::isfinite(length) && stiffness >= 0 && std::isfinite(stiffness) && damping >= 0 &&
               std::isfinite(damping) && std::isfinite(anchorX) && std::isfinite(anchorY) && std::isfinite(anchorZ) &&
               std::isfinite(targetX) && std::isfinite(targetY) && std::isfinite(targetZ);
    }
};
using Joint2D = Joint<2>;
using Joint3D = Joint<3>;

} // namespace Alpha::Engine::Physics
