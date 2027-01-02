#pragma once

#include <Alpha/Contracts/Rectangle.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/GameObject.hpp>
#include <cmath>
#include <type_traits>
#include <span>
#include <Alpha/Engine/GameLimits.hpp>
#include <Alpha/Engine/detail/GameBuffer.hpp>
#include <Alpha/Engine/RigidBody.hpp>
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
#include <Alpha/Engine/AdvancedPhysics.hpp>
#endif
#if ALPHA_PORTABLE_2D || ALPHA_PORTABLE_3D
#include <Alpha/Engine/PortableScene.hpp>
#endif
#if (ALPHA_PHYSICS_2D && !ALPHA_PORTABLE_2D) || (ALPHA_PHYSICS_3D && !ALPHA_PORTABLE_3D)
#include <Alpha/Engine/NativeScene.hpp>
#endif

namespace Alpha::Engine::Physics {
enum class BodySpace { None, Flat, Solid, Automatic };

struct AutomaticBodySpace {
    constexpr BodySpace operator()(unsigned) const { return BodySpace::Automatic; }
};

struct BodyRevision {
    enum class Source { None, Automatic, Layout };
    unsigned long long membership{};
    unsigned count{}, layout{};
    Source source{};
    bool operator==(const BodyRevision&) const = default;

    void include(unsigned size) {
        source = Source::None;
        if (size > count) count = size;
    }
    bool mayContain(unsigned index) const { return index < count; }
};

struct BodyRegistration {
    template<class Layer, class Component>
    static bool add(Layer& layer, unsigned index, const auto& item, const Component& body, float width, float height) {
        if constexpr (std::is_same_v<Component, RigidBody2D>) {
            const auto size = ColliderSize::forObject(item, {width, height, 1});
            return layer.add(index, item.transform(), body, size.x, size.y);
        } else {
            auto pose = item.transform();
            pose.scale = ColliderSize::forObject(item, pose.scale);
            return layer.add(index, pose, body, width, height);
        }
    }

    template<class Component>
    static Component* bodyFor(GameObject& item, BodySpace space, auto&& solid) {
        constexpr auto expected = std::is_same_v<Component, RigidBody2D> ? BodySpace::Flat : BodySpace::Solid;
        if (space != BodySpace::Automatic && space != expected) return nullptr;
        auto* body = item.getComponent<Component>();
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
        if constexpr (std::is_same_v<Component, RigidBody3D>) {
            if (body && (item.getComponent<MeshCollider3D>() || item.getComponent<ConvexCollider3D>())) return nullptr;
        }
#endif
#if ALPHA_PHYSICS_2D && ALPHA_PHYSICS_3D
        if (body && space == BodySpace::Automatic) {
            using Other = std::conditional_t<std::is_same_v<Component, RigidBody2D>, RigidBody3D, RigidBody2D>;
            if (item.getComponent<Other>() && (solid() != (expected == BodySpace::Solid))) return nullptr;
        }
#endif
        return body;
    }

    template<class Component>
    static bool reconcileLayer(auto& layer, unsigned count, auto& find, auto& space, auto& solid) {
        auto bodyAt = [&](auto& item, unsigned i) {
            return bodyFor<Component>(item, space(i), [&] { return solid(i); });
        };
        constexpr unsigned limit = GameLimits::dynamic ? 0 : (GameLimits::objects + 31) / 32;
        detail::GameBuffer<unsigned, limit> registered;
        const unsigned words = count / 32 + (count % 32 != 0);
        if (!registered.ensure(words)) return false;
        for (unsigned i = 0; i < words; ++i) registered[i] = 0;
        layer.retain([&](unsigned i) {
            auto* item = i < count ? find(i) : nullptr;
            if (!item || !bodyAt(*item, i)) return false;
            registered[i / 32] |= 1u << (i % 32);
            return true;
        });
        for (unsigned i = 0; i < count; ++i) {
            if (registered[i / 32] & (1u << (i % 32))) continue;
            auto* item = find(i);
            auto* body = item ? bodyAt(*item, i) : nullptr;
            if (!body) continue;
            const auto* rect = item->template getComponent<Rectangle>();
            if (!add(layer, i, *item, *body, rect ? rect->width : 1, rect ? rect->height : 1))
                return false;
        }
        return true;
    }
};

class ScenePhysics {
    float elapsed_{};
    BodyRevision registration_;
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
    AdvancedPhysics extra_;
#endif

    bool hasSolid([[maybe_unused]] unsigned index) const {
#if ALPHA_PHYSICS_3D
        return solid.contains(index);
#else
        return false;
#endif
    }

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
        registration_ = {};
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
        extra_.reset();
#endif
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
        return append(index, item, spatial, width, height);
    }

    bool append(unsigned index, GameObject& item, bool spatial, float width, float height) {
        return append(index, item, spatial ? BodySpace::Solid : BodySpace::Flat, width, height);
    }

    bool append(unsigned index, GameObject& item, BodySpace space, float width, float height) {
#if ALPHA_PHYSICS_2D
        if (registration_.mayContain(index) && flat.contains(index))
            return space == BodySpace::Flat || space == BodySpace::Automatic;
#endif
#if ALPHA_PHYSICS_3D
        if (registration_.mayContain(index) && solid.contains(index))
            return space == BodySpace::Solid || space == BodySpace::Automatic;
#endif
        if (index == ~0u) return false;
        registration_.include(index + 1);
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
        extra_.include(item);
#endif
        auto absent = [] { return false; };
#if ALPHA_PHYSICS_2D
        if (auto* rb = BodyRegistration::bodyFor<RigidBody2D>(item, space, absent))
            return BodyRegistration::add(flat, index, item, *rb, width, height);
#endif
#if ALPHA_PHYSICS_3D
        if (auto* rb = BodyRegistration::bodyFor<RigidBody3D>(item, space, absent))
            return BodyRegistration::add(solid, index, item, *rb, width, height);
#endif
        return true;
    }

    bool reconcile(unsigned long long membership, unsigned count, auto&& find) {
        const BodyRevision key{membership, count, 0, BodyRevision::Source::Automatic};
        if (registration_ == key) return true;
        if (!reconcile(membership, count, find, AutomaticBodySpace{})) return false;
        registration_ = key;
        return true;
    }

    bool reconcile(unsigned long long membership, unsigned count, auto&& find, auto&& space, unsigned layout) {
        const BodyRevision key{membership, count, layout, BodyRevision::Source::Layout};
        if (registration_ == key) return true;
        if (!reconcile(membership, count, find, space)) return false;
        registration_ = key;
        return true;
    }

    bool reconcile(unsigned long long, unsigned count, auto&& find, auto&& space) {
        registration_.include(count);
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
        extra_.reset();
        for (unsigned i = 0; i < count; ++i)
            if (auto* item = find(i)) extra_.include(*item);
#endif
        auto isSolid = [&](unsigned i) { return hasSolid(i); };
#if ALPHA_PHYSICS_2D
        if (!BodyRegistration::reconcileLayer<RigidBody2D>(flat, count, find, space, isSolid)) return false;
#endif
#if ALPHA_PHYSICS_3D
        if (!BodyRegistration::reconcileLayer<RigidBody3D>(solid, count, find, space, isSolid)) return false;
#endif
        return true;
    }

    template<class Space = AutomaticBodySpace, class Lookup = std::nullptr_t>
    [[nodiscard]] Status simulate(float dt, [[maybe_unused]] unsigned count, auto&& find, auto&& before,
                                  [[maybe_unused]] auto& runtime, float step = 1.f / 60,
                                  [[maybe_unused]] float units = 1, [[maybe_unused]] std::span<const unsigned> sourceIds = {},
                                  [[maybe_unused]] Space space = {}, [[maybe_unused]] Lookup lookup = {}) {
#if !ALPHA_PS1 || ALPHA_SCENE_ADVANCED_PHYSICS
        if (extra_.active()) {
            // Mirror layer selection for mixed scenes. A dormant component on
            // the other layer must not act as an obstacle or constrain a body.
            auto selected = [&](unsigned dimension, unsigned i) -> decltype(find(i)) {
                const auto expected = dimension == 2 ? BodySpace::Flat : BodySpace::Solid;
                const auto role = space(i);
                if (role != BodySpace::Automatic) return role == expected ? find(i) : nullptr;
                auto* item = find(i);
#if ALPHA_PHYSICS_2D && ALPHA_PHYSICS_3D
                if (item && item->template getComponent<RigidBody2D>() && item->template getComponent<RigidBody3D>()) {
                    const auto registered = hasSolid(i) ? BodySpace::Solid : BodySpace::Flat;
                    if (registered != expected) return nullptr;
                }
#endif
                return item;
            };
            return extra_.withSteps(count, [&]() -> Status {
                auto resources = runtime.resources();
                Status status;
                advance(dt, find, before, step, [&](float time) {
                    status = extra_.resolve(selected, resources, time, units, sourceIds, lookup);
                    return bool(status);
                }, [&]([[maybe_unused]] float time) {
#if ALPHA_SCENE_PHYSICS_EFFECTS
                    status = extra_.prepare(selected, resources, time, sourceIds);
                    if (!status) return false;
#endif
                    extra_.capture(find);
                    return true;
                });
                return status;
            });
        }
#endif
        advance(dt, find, before, step);
        return {};
    }

    template<class After = std::nullptr_t, class Prepare = std::nullptr_t>
    void advance(float dt, auto&& find, auto&& before, float step = 1.f / 60, After after = nullptr,
                 Prepare prepare = nullptr) {
        if (!(step >= .0001f && step <= 1.f) || !(dt >= 0) || !std::isfinite(dt))
            return;
        elapsed_ += dt < .1f ? dt : .1f;
        while (elapsed_ >= step) {
            elapsed_ -= step;
            before(step);
            if constexpr (!std::is_same_v<Prepare, std::nullptr_t>) if (!prepare(step)) break;
#if ALPHA_PHYSICS_2D
            flat.tick(decltype(flat)::Time(step), find);
#endif
#if ALPHA_PHYSICS_3D
            solid.tick(decltype(solid)::Time(step), find);
#endif
            if constexpr (!std::is_same_v<After, std::nullptr_t>) if (!after(step)) break;
        }
    }
};
}
