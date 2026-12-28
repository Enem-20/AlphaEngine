#pragma once

#include <Alpha/Engine/Asset.hpp>

namespace Alpha::Engine {

// A non-owning selection works with model paths in the editor and asset references in the game.
template<class T>
struct MeshLevels {
    const T* medium{};
    const T* distant{};
    float mediumDistance{20}, distantDistance{60};

    bool valid() const noexcept {
        return (!medium || (mediumDistance > 0 && mediumDistance <= 1.e18f)) &&
               (!distant || (distantDistance > 0 && distantDistance <= 1.e18f)) &&
               (!medium || !distant || mediumDistance < distantDistance);
    }

    const T& select(const T& base, const auto& position, const auto& eye) const noexcept {
        const float x = position.x - eye.x, y = position.y - eye.y, z = position.z - eye.z;
        const float distance2 = x*x + y*y + z*z;
        if (distant && distance2 >= distantDistance * distantDistance) return *distant;
        if (medium && distance2 >= mediumDistance * mediumDistance) return *medium;
        return base;
    }
};

// Empty levels fall back to the next finer model. Distances are in world units.
struct MeshLod {
    static constexpr auto type = "Alpha.MeshLod.v1";
    using Levels = MeshLevels<AssetRef<Model>>;
    AssetRef<Model> medium{}, distant{};
    float mediumDistance{Levels{}.mediumDistance}, distantDistance{Levels{}.distantDistance};

    Levels levels() const noexcept {
        return {medium.path.empty() ? nullptr : &medium, distant.path.empty() ? nullptr : &distant,
                mediumDistance, distantDistance};
    }
    bool valid() const noexcept { return levels().valid(); }

    const AssetRef<Model>& select(const AssetRef<Model>& base, const auto& position, const auto& eye) const noexcept {
        return levels().select(base, position, eye);
    }
};

}
