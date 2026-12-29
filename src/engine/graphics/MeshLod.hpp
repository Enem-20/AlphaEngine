#pragma once

#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Contracts/Transform.hpp>

namespace Alpha::Engine {

namespace mesh_lod {
constexpr float magnitude(float n) noexcept { return n<0 ? -n : n; }
constexpr float scale(const Transform& t) noexcept {
    const float x=magnitude(t.scale.x), y=magnitude(t.scale.y), z=magnitude(t.scale.z);
    return x>=y && x>=z ? x : y>=z ? y : z;
}
}

// A non-owning selection works with model paths in the editor and asset references in the game.
template<class T>
struct MeshLevels {
    const T* medium{};
    const T* distant{};
    float mediumDistance{20}, distantDistance{60};
    float radius{};

    bool valid() const noexcept {
        return radius>=0 && radius<=1.e18f &&
               (!medium || (mediumDistance > 0 && mediumDistance <= 1.e18f)) &&
               (!distant || (distantDistance > 0 && distantDistance <= 1.e18f)) &&
               (!medium || !distant || mediumDistance < distantDistance);
    }

    const T& select(const T& base, const auto& position, const auto& eye) const noexcept {
        const float x = position.x - eye.x, y = position.y - eye.y, z = position.z - eye.z;
        return at(base, x*x+y*y+z*z, 1.f);
    }

    // Distances are authored at 60 degrees vertical FOV, unit scale. Compare
    // squared projected sizes without a square root or per-tile division.
    const T& select(const T& base, const Transform& t, Vec3 eye, float focal,
                    float halfHeight=1) const noexcept {
        if (!radius) return select(base,t.position,eye);
        const float x=t.position.x-eye.x, y=t.position.y-eye.y, z=t.position.z-eye.z;
        const float distance2=x*x+y*y+z*z;
        const float scale=mesh_lod::scale(t), extent=radius*scale;
        if (distance2<=extent*extent || !(focal>0)) return base;
        return at(base,distance2*halfHeight*halfHeight,scale*focal*.577350269f);
    }

    // X/Y are multiplied by focal, Z is positive camera depth. Use a box
    // enclosing the sphere in view space. Zero width skips the horizontal test
    // on passes whose aspect ratio is not yet known.
    bool visible(const Transform& t, Vec3 projected, float focal, float halfWidth, float halfHeight,
                 float nearPlane=0, float farPlane=1.e30f) const noexcept {
        if (!radius || !(focal>0)) return true;
        const float r=radius*mesh_lod::scale(t);
        const float pad=r+.001f*(1.f+r+mesh_lod::magnitude(projected.z));
        const float depth=projected.z+pad;
        if (depth<nearPlane || projected.z-pad>farPlane) return false;
        const float edge=pad*focal;
        return !(halfWidth>0 && mesh_lod::magnitude(projected.x)>edge+depth*halfWidth) &&
               !(halfHeight>0 && mesh_lod::magnitude(projected.y)>edge+depth*halfHeight);
    }

private:
    const T& at(const T& base, float distance2, float factor) const noexcept {
        const float low = distantDistance*factor, mid = mediumDistance*factor;
        if (distant && distance2 >= low*low) return *distant;
        if (medium && distance2 >= mid*mid) return *medium;
        return base;
    }
};

// Empty levels fall back to the next finer model. Distances are in world units.
struct MeshLod {
    static constexpr auto type = "Alpha.MeshLod.v1";
    using Levels = MeshLevels<AssetRef<Model>>;
    AssetRef<Model> medium{}, distant{};
    float mediumDistance{Levels{}.mediumDistance}, distantDistance{Levels{}.distantDistance};
    // A local-space sphere enclosing all variants, centred at the mesh pivot.
    // Zero preserves distance-only selection for existing and unbounded assets.
    float radius{};

    Levels levels() const noexcept {
        return {medium.path.empty() ? nullptr : &medium, distant.path.empty() ? nullptr : &distant,
                mediumDistance, distantDistance, radius};
    }
    bool valid() const noexcept { return levels().valid(); }

    const AssetRef<Model>& select(const AssetRef<Model>& base, const auto& position, const auto& eye) const noexcept {
        return levels().select(base, position, eye);
    }
    const AssetRef<Model>& select(const AssetRef<Model>& base, const Transform& t, Vec3 eye, float focal,
                                  float halfHeight=1) const noexcept {
        return levels().select(base,t,eye,focal,halfHeight);
    }

    bool visible(const Transform& t, Vec3 projected, float focal, float halfWidth, float halfHeight,
                 float nearPlane=0, float farPlane=1.e30f) const noexcept {
        return levels().visible(t,projected,focal,halfWidth,halfHeight,nearPlane,farPlane);
    }
};

}
