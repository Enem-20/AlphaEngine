#pragma once

#include <Alpha/Engine/GameObject.hpp>
#include <cmath>
#include <Alpha/Engine/RigidBody.hpp>
#if ALPHA_PORTABLE_2D || ALPHA_PORTABLE_3D
#include <Alpha/Engine/PortableScene.hpp>
#endif
#if (ALPHA_PHYSICS_2D && !ALPHA_PORTABLE_2D) || (ALPHA_PHYSICS_3D && !ALPHA_PORTABLE_3D)
#include <Alpha/Engine/NativeScene.hpp>
#endif

namespace Alpha::Engine::Physics {
class ScenePhysics {
    float elapsed_{};

  public:
#if ALPHA_PORTABLE_2D
    PortableLayer<2, RigidBody2D> flat;
    auto& plane() { return flat; }
#elif ALPHA_PHYSICS_2D
    native::Layer<native::Plane> flat;
    auto& plane() { return flat.world(); }
#endif
#if ALPHA_PHYSICS_2D
    void pixelsPerUnit(float n) { flat.pixelsPerUnit(n); }
#endif
#if ALPHA_PORTABLE_3D
    PortableLayer<3, RigidBody3D> solid;
#elif ALPHA_PHYSICS_3D
    native::Layer<native::Space> solid;
    auto& space() { return solid.world(); }
#endif
    void reset() {
        elapsed_ = 0;
#if ALPHA_PHYSICS_2D
        flat.reset();
#endif
#if ALPHA_PHYSICS_3D
        solid.reset();
#endif
    }
    bool reserveReplacement([[maybe_unused]] unsigned flatBodies, [[maybe_unused]] unsigned solidBodies) {
#if ALPHA_PORTABLE_2D
        if (!flat.reserve(flatBodies)) return false;
#endif
#if ALPHA_PORTABLE_3D
        if (!solid.reserve(solidBodies)) return false;
#endif
        return true;
    }
#if !ALPHA_PS1
    void inheritSettings(const ScenePhysics& previous) {
#if ALPHA_PHYSICS_2D
        flat.inheritSettings(previous.flat);
#endif
#if ALPHA_PHYSICS_3D
        solid.inheritSettings(previous.solid);
#endif
    }
#endif
    bool add(unsigned index, GameObject& item, bool spatial, float width = 0, float height = 0) {
#if ALPHA_PHYSICS_2D
        if (!spatial)
            if (auto* rb = item.getComponent<RigidBody2D>())
                return flat.add(index, item.transform(), *rb, width, height);
#endif
#if ALPHA_PHYSICS_3D
        if (spatial)
            if (auto* rb = item.getComponent<RigidBody3D>())
                return solid.add(index, item.transform(), *rb, width, height);
#endif
        return true;
    }

    void advance(float dt, auto&& find, auto&& before, float step = 1.f / 60) {
        if (!(step >= .0001f && step <= 1.f) || !(dt >= 0) || !std::isfinite(dt))
            return;
        elapsed_ += dt < .1f ? dt : .1f;
        while (elapsed_ >= step) {
            elapsed_ -= step;
            before(step);
#if ALPHA_PHYSICS_2D
            flat.tick(decltype(flat)::Time(step), find);
#endif
#if ALPHA_PHYSICS_3D
            solid.tick(decltype(solid)::Time(step), find);
#endif
        }
    }
};
}
