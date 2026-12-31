#pragma once

#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Engine/Camera3D.hpp>
#include <Alpha/Engine/FixedMath.hpp>
#include <cmath>

namespace Alpha::Engine {

// A shot describes a desired view. The output Camera3D keeps its render
// priority, view mask and render target for the entire transition.
struct CameraShot3D {
    static constexpr auto type = "Alpha.CameraShot3D.v1";
    enum Mode : unsigned { Follow, Orbit, Rail, Fixed };
    unsigned mode{Follow};
    Vec3 offset{0, 2, 5};
    float height{1}, distance{5}, yaw{}, pitch{15};
    unsigned spline{};
    float t{}, duration{};
    bool loop{}, lookAt{true};
    float fov{}, blend{.35f}, damping{};

    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("mode", v.mode);
        visit("offsetX", v.offset.x);
        visit("offsetY", v.offset.y);
        visit("offsetZ", v.offset.z);
        visit("height", v.height);
        visit("distance", v.distance);
        visit("yaw", v.yaw);
        visit("pitch", v.pitch);
        visit("spline", v.spline);
        visit("t", v.t);
        visit("duration", v.duration);
        visit("loop", v.loop);
        visit("lookAt", v.lookAt);
        visit("fov", v.fov);
        visit("blend", v.blend);
        visit("damping", v.damping);
    }
    static constexpr void editorChoices(auto choice) {
        choice("mode", Follow, "Follow");
        choice("mode", Orbit, "Orbit");
        choice("mode", Rail, "Rail");
        choice("mode", Fixed, "Fixed");
    }
    bool valid() const {
        return mode <= Fixed && std::isfinite(offset.x) && std::isfinite(offset.y) && std::isfinite(offset.z) &&
               std::isfinite(height) && FixedMath::positive(distance) && std::isfinite(yaw) &&
               std::abs(pitch) <= 89 && FixedMath::nonnegative(t) && t <= 1 && FixedMath::nonnegative(duration) &&
               (fov == 0 || Camera3D::validFov(fov)) && FixedMath::nonnegative(blend) &&
               FixedMath::nonnegative(damping) && FixedMath::finiteSum(blend, damping);
    }
};

// Place a box in world space using its owner's position and rotation.
// Use scene source IDs for both references. A zero rig applies to all rigs.
struct CameraZone3D {
    static constexpr auto type = "Alpha.CameraZone3D.v1";
    unsigned shot{}, rig{};
    int priority{};
    Vec3 half{1, 1, 1};
    bool enabled{true};

    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("shot", v.shot);
        visit("rig", v.rig);
        visit("priority", v.priority);
        visit("halfX", v.half.x);
        visit("halfY", v.half.y);
        visit("halfZ", v.half.z);
        visit("enabled", v.enabled);
    }
    bool valid() const {
        return half.x > 0 && half.y > 0 && half.z > 0 && std::isfinite(half.x + half.y + half.z);
    }
};

struct CameraRig3D {
    static constexpr auto type = "Alpha.CameraRig3D.v1";
    unsigned target{}, shot{};
    bool zones{true};
    float radius{.2f};
    unsigned obstacles{~0u};
    CameraShot3D base{};

    // Per-output history contains values only. No pointers survive stream
    // eviction, a scene save or an ECS relocation.
    struct View {
        Vec3 position{}, rotation{};
        float fov{};
    };
    struct Playback {
        View home{}, from{};
        unsigned active{}, mode{}, path{};
        float time{}, progress{1};
        bool initialized{}, arc{};
    } playback{};

    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("target", v.target);
        visit("shot", v.shot);
        visit("zones", v.zones);
        visit("radius", v.radius);
        visit("obstacles", v.obstacles);
        CameraShot3D::editorFields(v.base, visit);
    }
    static constexpr void editorChoices(auto choice) { CameraShot3D::editorChoices(choice); }
    bool valid() const { return FixedMath::nonnegative(radius) && base.valid(); }
};

} // namespace Alpha::Engine
