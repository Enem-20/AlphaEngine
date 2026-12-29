#pragma once

#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/NavMesh.hpp>
#include <Alpha/Engine/WorldChunk.hpp>

namespace Alpha::Engine::AI {

// Store object IDs across ticks, never component pointers. The triangle
// cache is allocated only for carving. A scene with just links needs none.
template<template<class> class Buffer, unsigned Limit>
class NpcNavigation {
    using Id = decltype(std::declval<GameObject&>().id());
    struct Carver {
        Id id{};
        SpatialBounds previous{};
        bool active{};
    };
    Physics::NavOverlay overlay_;
    Buffer<Carver> carvers_;
    Buffer<Id> ids_;
    Buffer<SpatialBounds> bounds_;
    Buffer<Physics::NavBlock> pages_;
    Buffer<Physics::NavConnection> links_;
    Buffer<WorldChunk::Resident> regions_;
    unsigned count_{}, linkCount_{};
    const Physics::NavTriangle* source_{};
    const Physics::NavOverlay* external_{};
    unsigned size_{}, revision_{};
    bool reset_{true};

    static bool same(const SpatialBounds& a, const SpatialBounds& b) {
        auto equal = [](Vec3 x, Vec3 y) { return x.x == y.x && x.y == y.y && x.z == y.z; };
        return equal(a.min, b.min) && equal(a.max, b.max);
    }

  public:
    unsigned touched{}, generated{};
    void invalidate() { reset_ = true; }
    Status refresh(auto& world, std::span<Physics::NavTriangle> output, bool reuse) {
        const unsigned count = world.navigationSlots;
        if (!regions_.ensure(count)) return fail("Cannot reserve resident navigation records");
        auto cache = regions_.values.first(count);
        if (!reuse) std::fill(cache.begin(), cache.end(), WorldChunk::Resident{});
        auto result = world.refreshNavigation(output, cache);
        if (!result) return fail(result.error());
        generated = *result;
        invalidate();
        return {};
    }
    Status collect(auto& runtime, unsigned obstacles, unsigned links) {
        reset_ = true;
        count_ = obstacles;
        linkCount_ = links;
        if (!count_ && !linkCount_) return {};
        if (count_ > Limit || linkCount_ > Limit) return fail("NPC navigation object capacity exceeded");
        if (!carvers_.ensure(count_) || !bounds_.ensure(count_) ||
            !ids_.ensure(linkCount_) || !links_.ensure(linkCount_)) return fail("Cannot reserve scene navigation");
        unsigned n{}, k{};
        runtime.template each<GameObject>([&](auto& item) {
            if (item.template getComponent<Physics::NavObstacle>()) carvers_.values[n++] = {item.id()};
            if (item.template getComponent<Physics::NavLink>()) ids_.values[k++] = item.id();
        });
        return {};
    }

    Status update(auto& runtime, Physics::NavMesh& mesh, auto changed) {
        using namespace Physics;
        const auto source = mesh.triangles();
        touched = 0;
        const bool bind = reset_ || source_ != source.data() || size_ != source.size() || external_ != mesh.overlay();
        if (bind) {
            source_ = source.data();
            size_ = unsigned(source.size());
            external_ = mesh.overlay();
            changed(nullptr, NavTriangle::none);
        }
        if (!count_ && !linkCount_) {
            if (external_ && revision_ != external_->revision()) {
                revision_ = external_->revision();
                changed(nullptr, NavTriangle::none);
            }
            reset_ = false;
            return {};
        }
        if (external_) return fail("Use either scene navigation components or an external navigation overlay");
        if (bind) {
            reset_ = true;
            const auto pages = count_ ? NavOverlay::blockCount(size_) : 0;
            if (!pages_.ensure(pages) ||
                !overlay_.bind(source, pages_.values.first(pages), links_.values.first(linkCount_)))
                return fail("Cannot reserve NPC obstacle cache");
        }

        // Capture all current bounds before recomputing any overlap. Removing
        // one carver must not reopen a triangle still covered by another.
        unsigned live{};
        for (auto& slot : carvers_.values.first(count_)) {
            const auto* item = runtime.findObject(slot.id);
            if (!item || !item->active()) continue;
            const auto* part = item->template getComponent<NavObstacle>();
            if (!part || !part->enabled) continue;
            auto box = part->bounds(*item);
            if (!part->valid() || !box.valid()) return fail("Invalid navigation obstacle");
            bounds_.values[live++] = box;
        }
        const auto solids = bounds_.values.first(live);
        auto rebuild = [&](SpatialBounds dirty) {
            const auto revision = overlay_.revision();
            auto affected = dirty;
            touched += overlay_.rebuild(dirty, solids, bind ? nullptr : &affected);
            if (!bind && revision != overlay_.revision()) changed(&affected, NavTriangle::none);
        };
        unsigned index{};
        for (auto& slot : carvers_.values.first(count_)) {
            const auto* item = runtime.findObject(slot.id);
            const auto* part = item && item->active() ? item->template getComponent<NavObstacle>() : nullptr;
            const bool active = part && part->enabled;
            const auto box = active ? solids[index++] : SpatialBounds{};
            if (!bind && slot.active == active && (!active || same(slot.previous, box))) continue;
            if (!bind && slot.active) rebuild(slot.previous);
            if (active) rebuild(box);
            slot = {slot.id, box, active};
        }
        for (unsigned i = 0; i < linkCount_; ++i) {
            const auto* item = runtime.findObject(ids_.values[i]);
            const auto* part = item && item->active() ? item->template getComponent<NavLink>() : nullptr;
            const auto& old = links_.values[i];
            if (!part) {
                if (!old.assigned) continue;
                overlay_.removeLink(i);
            } else {
                if (old.assigned && *part == old.link) continue;
                if (!overlay_.setLink(i, *part, solids)) return fail("Invalid navigation link");
            }
            if (!bind) changed(nullptr, i);
        }
        reset_ = false;
        mesh = NavMesh(overlay_);
        return {};
    }
};

} // namespace Alpha::Engine::AI
