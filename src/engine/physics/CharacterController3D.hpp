#pragma once

#include <Alpha/Engine/PhysicsQueries.hpp>
#include <Alpha/Engine/FixedMath.hpp>

namespace Alpha::Engine::Physics {
namespace limits {
constexpr bool capsule(float radius, float height) {
#if ALPHA_PS1
    const auto r = std::bit_cast<unsigned>(radius), h = std::bit_cast<unsigned>(height);
    // Doubling a subnormal shifts its significand instead of the exponent.
    return FixedMath::positive(radius) && h < 0x7f800000u && h >= r + std::min(r, 0x800000u);
#else
    return radius > 0 && height >= 2 * radius && std::isfinite(height);
#endif
}
}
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
        return limits::capsule(radius, height) && FixedMath::nonnegative(slopeLimit) && slopeLimit < 90 &&
               FixedMath::nonnegative(stepHeight) && FixedMath::nonnegative(snapDistance) &&
               FixedMath::positive(skin) && skin < radius;
    }
    template<bool Indexed>
    CharacterMotion3D move(const PhysicsQueries<3, Indexed>& world, Vec3 start, Vec3 displacement,
                           QueryFilter filter = {}) const {
        return moveOn(world, start, displacement, filter);
    }
    // Scene adapters can combine primitive sweeps with mesh and convex casts.
    template<class Contact = std::nullptr_t>
    CharacterMotion3D moveOn(const auto& world, Vec3 start, Vec3 displacement, QueryFilter filter = {},
                             Contact&& contact = nullptr) const {
        using namespace query;
        CharacterMotion3D out{start};
        if (!valid() || !std::isfinite(dot(displacement, displacement)) || !std::isfinite(dot(start, start))) {
            out.blocked = true;
            return out;
        }
        if constexpr (requires { world.flatMotion(*this, start, displacement, filter, out); })
            if (world.flatMotion(*this, start, displacement, filter, out)) return out;
        const float walkable = std::cos(slopeLimit * Levels::Basis::rad);
        auto cast = [&](Vec3 from, Vec3 delta) { return world.capsuleCast(from, delta, radius, height, filter, true); };
        auto ground = [&](Vec3 p, float distance, float lift) {
            auto hit = cast(p, {0, -distance, 0});
            if (!hit || !stepHeight || hit.normal.y <= 0 || hit.normal.y >= walkable) return hit;
            // At small time steps the bottom hemisphere first touches the
            // steep edge of a stair. Verify a walkable tread one radius in,
            // but advance the feet only as far as the requested displacement.
            const Vec3 inward{-hit.normal.x, 0, -hit.normal.z};
            const Vec3 ahead = mul(inward, (radius + skin) / length(inward));
            const Vec3 up{0, lift, 0}, raised = add(p, up);
            if ((lift && cast(p, up)) || cast(raised, ahead)) return hit;
            const auto tread = cast(add(raised, ahead), {0, -lift - hit.distance - skin, 0});
            if (tread && tread.index == hit.index && tread.id == hit.id && tread.normal.y >= walkable &&
                tread.distance >= skin && lift + hit.distance - tread.distance <= stepHeight + skin)
                hit.normal = tread.normal;
            return hit;
        };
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
        const auto support = displacement.y <= 0 ? ground(p, snapDistance + skin, stepHeight + skin) : QueryHit<3>{};
        const bool walking = support && support.normal.y >= walkable;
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
                    bool wall = false;
                    if constexpr (requires { world.blocksStep(hit, raised, across, radius, height); })
                        wall = world.blocksStep(hit, raised, across, radius, height);
                    if (!wall && !cast(p, up) && !cast(raised, across)) {
                        const auto floor = ground(end, up.y + snapDistance + skin, 0);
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
                    // A downhill response can redirect the remaining leg of
                    // the sweep. Other obstacles still constrain that leg.
                    if constexpr (requires { contact.slide(n, remaining); })
                        if (contact.slide(n, remaining)) continue;
                    n.y = 0;
                    n = mul(n, 1 / length(n));
                }
            } else if (remaining.y < 0) {
                // A walkable floor absorbs the vertical fall. Project only
                // horizontal input onto a ramp, or idle actors drift downhill.
                remaining.y = 0;
                if (dot(remaining, n) >= 0) continue;
            }
            const float into = dot(remaining, n);
            if (into >= -1.e-6f) break;
            remaining = sub(remaining, mul(n, into));
        }
        if (displacement.y <= 0) {
            auto hit = ground(p, (walking ? snapDistance : 0.f) + 2 * skin, stepHeight + skin);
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
