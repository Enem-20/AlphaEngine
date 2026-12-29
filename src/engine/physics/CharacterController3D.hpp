#pragma once

#include <Alpha/Engine/PhysicsQueries.hpp>

namespace Alpha::Engine::Physics {
struct CharacterMotion3D {
    Vec3 position{}, groundNormal{};
    std::uint64_t ground{};
    bool grounded{}, hitWall{}, hitCeiling{}, stepped{}, blocked{};
};

// Kinematic upright capsule. Position is its centre, displacement includes gravity supplied by the game.
struct CharacterController3D {
    static constexpr auto type = "Alpha.CharacterController3D.v1";
    float radius{.35f}, height{1.8f}, slopeLimit{45}, stepHeight{.3f}, snapDistance{.08f}, skin{.001f};
    bool valid() const {
        return radius > 0 && height >= 2 * radius && slopeLimit >= 0 && slopeLimit < 90 && stepHeight >= 0 &&
               snapDistance >= 0 && skin > 0 && skin < radius && std::isfinite(height) && std::isfinite(stepHeight) &&
               std::isfinite(snapDistance);
    }
    template<bool Indexed>
    CharacterMotion3D move(const PhysicsQueries<3, Indexed>& world, Vec3 start, Vec3 displacement,
                           QueryFilter filter = {}) const {
        using namespace query;
        CharacterMotion3D out{start};
        if (!valid() || !std::isfinite(length(displacement)) || !std::isfinite(length(start))) {
            out.blocked = true;
            return out;
        }
        const float walkable = std::cos(slopeLimit * Levels::Basis::rad);
        auto cast = [&](Vec3 from, Vec3 delta) { return world.capsuleCast(from, delta, radius, height, filter, true); };
        auto ground = [&](Vec3 p, float distance) { return cast(p, {0, -distance, 0}); };
        auto& p = out.position;
        // Resolve spawns inside geometry before consuming motion. Refuse impossible fits.
        for (int iteration = 0;; ++iteration) {
            auto hit = cast(p, {});
            if (!hit) break;
            if (iteration == 4) {
                out.blocked = true;
                out.position = start;
                return out;
            }
            p = add(p, mul(hit.normal, hit.penetration + skin));
        }
        auto support = ground(p, snapDistance + skin);
        const bool walking = displacement.y <= 0 && support && support.normal.y >= walkable;
        auto remaining = displacement;
        for (int iteration = 0; iteration < 5; ++iteration) {
            const float magnitude = length(remaining);
            if (magnitude < 1.e-6f) break;
            const auto hit = cast(p, remaining);
            if (!hit) {
                p = add(p, remaining);
                break;
            }
            float fraction = std::clamp((hit.distance - skin) / magnitude, 0.f, 1.f);
            p = add(p, mul(remaining, fraction));
            remaining = mul(remaining, 1 - fraction);
            auto n = hit.normal;
            if (n.y < walkable) {
                out.hitCeiling |= n.y < -.5f;
                out.hitWall |= n.y >= -.5f;
                // Check headroom, then the whole horizontal leg, then a walkable landing.
                if (walking && stepHeight > 0 && n.y >= -.01f) {
                    Vec3 up{0, stepHeight + skin, 0}, across{remaining.x, 0, remaining.z};
                    const Vec3 raised = add(p, up), end = add(raised, across);
                    if (!cast(p, up) && !cast(raised, across)) {
                        const auto floor = ground(end, up.y + snapDistance + skin);
                        if (floor && floor.normal.y >= walkable && floor.distance >= skin) {
                            p = end;
                            p.y -= floor.distance - skin;
                            out.stepped = true;
                            break;
                        }
                    }
                }
                // A steep positive normal must never convert horizontal input into climbing.
                if (n.y > 0) {
                    n.y = 0;
                    n = mul(n, 1 / length(n));
                }
            }
            const float into = dot(remaining, n);
            if (into >= -1.e-6f) break;
            remaining = sub(remaining, mul(n, into));
        }
        if (displacement.y <= 0) {
            auto hit = ground(p, (walking ? snapDistance : 0.f) + 2 * skin);
            if (hit && hit.normal.y >= walkable) {
                p.y -= hit.distance - skin;
                out.grounded = true;
                out.ground = hit.id;
                out.groundNormal = hit.normal;
            }
        }
        return out;
    }
};
} // namespace Alpha::Engine::Physics
