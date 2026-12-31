#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/CameraRig3D.hpp>
#include <Alpha/Engine/FixedMath.hpp>
#include <Alpha/Engine/PhysicsQueries.hpp>
#include <Alpha/Engine/Spline3D.hpp>

namespace Alpha::Engine {

// A resolved shot borrows its inputs only during the current camera step.
// This layer does not know about scene IDs, component ownership or a renderer.
class CameraMotion3D {
    using View = CameraRig3D::View;
    using Playback = CameraRig3D::Playback;
    static constexpr float rad = Levels::Basis::rad;

    static float heading(float y, float x) {
#if ALPHA_PS1
        return FixedMath::heading(y, x) / rad;
#else
        return std::atan2(y, x) / rad;
#endif
    }
    static Vec3 look(Vec3 direction, Vec3 fallback) {
        const float horizontal = std::sqrt(direction.x * direction.x + direction.z * direction.z);
        if (horizontal < 1.e-6f && std::abs(direction.y) < 1.e-6f) return fallback;
        const float yaw = horizontal < 1.e-6f ? fallback.y : heading(-direction.x, -direction.z);
        return {heading(direction.y, horizontal), yaw, 0};
    }
    static bool follows(unsigned mode) { return mode == CameraShot3D::Follow || mode == CameraShot3D::Orbit; }
    static Vec3 orbit(float radius, float yawDegrees, float pitchDegrees) {
        auto rotation = [](float degrees) -> FixedMath::Rotation {
#if ALPHA_PS1
            return FixedMath::rotation(degrees * rad);
#else
            return {std::sin(degrees * rad), std::cos(degrees * rad)};
#endif
        };
        const auto yaw = rotation(yawDegrees), pitch = rotation(pitchDegrees);
        const float distance = radius * pitch.cosine;
        return {distance * yaw.sine, radius * pitch.sine, distance * yaw.cosine};
    }
    static View interpolate(const View& a, const View& b, float t) {
        using namespace Physics::query;
        if (t >= 1) return b;
        if (t <= 0) return a;
        auto angle = [t](float x, float y) {
            float delta = y - x;
            if (std::abs(delta) > 180) delta -= 360 * std::floor(delta / 360 + .5f);
            return x + delta * t;
        };
        const auto x = a.rotation, y = b.rotation;
        return {add(a.position, mul(sub(b.position, a.position), t)),
                {angle(x.x, y.x), angle(x.y, y.y), angle(x.z, y.z)},
                a.fov + (b.fov - a.fov) * t};
    }
    static bool valid(View view) {
        return Physics::query::finite(view.position) && Physics::query::finite(view.rotation) &&
               Camera3D::validFov(view.fov);
    }

  public:
    struct Source {
        const CameraShot3D& shot;
        unsigned id{};
        const Transform* fixed{};
        const Vec3* target{};
        Spline3D rail{};
    };

    // Resolve obstruction after blending, so even the intermediate view
    // cannot put a wall between the camera and its subject.
    static Status step(Playback& playback, Transform& eye, Camera3D& lens,
                       Source source, float dt, auto&& constrain) {
        using namespace Physics::query;
        const auto& shot = source.shot;
        const View current{eye.position, eye.rotation, lens.verticalFov};
        if (!FixedMath::nonnegative(dt) || !valid(current) || !shot.valid() ||
            (source.target && !finite(*source.target))) return fail("Invalid camera shot inputs");
        if (!source.target && follows(shot.mode))
            return {}; // Keep the last view while a streamed target is away.

        auto next = playback;
        if (!next.initialized) next.home = current;
        if (!next.initialized || next.active != source.id || next.mode != shot.mode || next.path != shot.spline) {
            next.arc = next.initialized && follows(next.mode) && follows(shot.mode);
            next.from = current;
            next.active = source.id;
            next.mode = shot.mode;
            next.path = shot.spline;
            next.time = 0;
            next.progress = next.initialized ? 0.f : 1.f;
        }
        Vec3 focus{};
        if (source.target) {
            focus = *source.target;
            focus.y += shot.height;
            if (!finite(focus)) return fail("Invalid camera target");
        }
        View desired = next.home;
        if (shot.fov) desired.fov = shot.fov;
        if (shot.mode == CameraShot3D::Fixed) {
            if (source.fixed) {
                desired.position = source.fixed->position;
                desired.rotation = source.fixed->rotation;
            }
        } else if (shot.mode == CameraShot3D::Rail) {
            if (!source.rail.segments()) return fail("Missing or invalid camera spline");
            float t = shot.t;
            if (shot.duration > 0) {
                next.time += dt / shot.duration;
                if (!std::isfinite(next.time)) return fail("Camera rail time overflow");
                if (next.time >= 1) next.time = shot.loop ? next.time - std::floor(next.time) : 1;
                t += next.time;
                if (shot.loop && t >= 1) t -= 1;
            }
            desired.position = source.rail.position(t);
            if (!source.target || !shot.lookAt) desired.rotation = look(source.rail.tangent(t), current.rotation);
        } else {
            desired.position = add(focus, shot.mode == CameraShot3D::Orbit ?
                                          orbit(shot.distance, shot.yaw, shot.pitch) : shot.offset);
        }

        const bool tracked = source.target && (shot.lookAt || follows(shot.mode));
        if (tracked) desired.rotation = current.rotation;
        if (!valid(desired)) return fail("Invalid camera position or rotation");
        if (next.progress < 1) {
            next.progress = shot.blend ? std::min(1.f, next.progress + dt / shot.blend) : 1;
            const float p = next.progress, weight = p * p * (3 - 2 * p);
            if (p < 1 && tracked) desired.rotation = look(sub(focus, desired.position), current.rotation);
            if (next.arc && p > 0 && p < 1) {
                // An ordinary lerp between opposite views crosses the subject.
                // Blend on the viewing sphere instead, even when the target moves.
                auto first = next.from;
                const auto start = sub(focus, first.position);
                first.rotation = look(start, first.rotation);
                const float a = length(start), b = length(sub(focus, desired.position));
                desired = interpolate(first, desired, weight);
                desired.position = add(focus, orbit(a + (b - a) * weight, desired.rotation.y, -desired.rotation.x));
            } else desired = interpolate(next.from, desired, weight);
        } else if (next.initialized && shot.damping > 0) {
            desired = interpolate(current, desired, dt / (shot.damping + dt));
        }
        if (tracked || next.initialized) {
            auto resolved = constrain(tracked ? focus : current.position, desired.position);
            if (!resolved) return fail(resolved.error());
            desired.position = *resolved;
            if (tracked && next.progress == 1) desired.rotation = look(sub(focus, desired.position), desired.rotation);
        }
        if (!valid(desired)) return fail("Invalid camera movement");
        next.initialized = true;
        playback = next;
        eye.position = desired.position;
        eye.rotation = desired.rotation;
        lens.verticalFov = desired.fov;
        return {};
    }
};

} // namespace Alpha::Engine
