#pragma once
#include <Alpha/Engine/WorldObjects.hpp>
#include <Alpha/Engine/WorldStream.hpp>
#include <Alpha/Engine/detail/WorldTravellers.hpp>

namespace Alpha::Engine::detail {

// Layout changes must never apply a patch to a different object. The per-object
// baseline checksum additionally covers changes to component defaults.
inline unsigned worldKey(const auto& world) {
    auto key = fixed_detail::mix(fixed_detail::hash("Alpha.World.v1"), fixed_detail::hash(world.scene));
    auto mix = [&](unsigned value) { key = fixed_detail::mix(key, value); };
    mix(world.flat);
    mix(world.revision);
    for (const auto& region : world.regions) {
        mix(region.path ? fixed_detail::hash(region.path) : 0);
        for (float v : {region.center.x, region.center.y, region.center.z}) mix(fixed_detail::bitsOf<unsigned>(v));
    }
    for (unsigned id : world.offsets) mix(id);
    for (unsigned id : world.managed) mix(id);
    return key;
}

inline unsigned nearestRegion(const auto& world, Vec3 p) {
    if (world.flat) p.z = 0;
    if (!validRegionPoint(p)) return ~0u;
    float closest{};
    unsigned result = ~0u;
    for (unsigned i = 0; i < world.regions.size(); ++i) {
        const auto c = world.regions[i].center;
        const float d = lengthSquared({p.x - c.x, p.y - c.y, world.flat ? 0.f : p.z - c.z});
        if (result == ~0u || d < closest) {
            closest = d;
            result = i;
        }
    }
    return result;
}

// Static deltas and mobile entities draw on one scene budget.
class WorldState {
    WorldObjects objects_;
    WorldTravellers actors_;
    unsigned budget_{}, peak_{};

    auto skip() const {
        const auto* actors = actors_.bytes() ? &actors_ : nullptr;
        return [actors](unsigned slot) { return actors && actors->owns(slot); };
    }
    void reserveObjects() { objects_.limit(budget_, actors_.bytes()); }
    void reserveActors() { actors_.limit(budget_ - objects_.usage().bytes); }
    void record() {
        const unsigned n = objects_.usage().bytes + actors_.bytes();
        if (n > peak_) peak_ = n;
    }

public:
    void resizeBudget(unsigned budget) {
        budget_ = budget;
        reserveObjects();
        reserveActors();
    }
    void clear(unsigned budget = 0) {
        objects_.clear(budget);
        actors_.clear();
        budget_ = budget;
        peak_ = 0;
    }
    void swap(WorldState& other) {
        objects_.swap(other.objects_);
        actors_.swap(other.actors_);
        std::swap(budget_, other.budget_);
        std::swap(peak_, other.peak_);
    }
    const auto& actors() const { return actors_; }
    unsigned bytes(unsigned id) const { return objects_.bytes(id) + actors_.bytes(id); }
    WorldObjectUsage usage() const {
        auto result = objects_.usage();
        result.budget = budget_;
        result.saved += actors_.saved();
        result.bytes += actors_.bytes();
        if (result.peak < peak_) result.peak = peak_;
        return result;
    }
    Status track(unsigned key, unsigned slot, auto& object, const auto& world) {
        reserveActors();
        auto result = actors_.track(key, slot, object, nearestRegion(world, object.transform().position));
        record();
        return result;
    }
    Status follow(unsigned key, auto& runtime, auto& scenes, const auto& world, const auto& bindings) {
        for (unsigned i = 0; i < world.managed.size(); ++i) {
            if (world.managed[i] != key) continue;
            unsigned region{};
            while (world.offsets[region + 1] <= i) ++region;
            reserveActors();
            auto result = actors_.follow(key, bindings[i], runtime, scenes, bindings.region(world, region),
                                         [&](Vec3 p) { return nearestRegion(world, p); });
            record();
            return result;
        }
        return fail("Only streamed objects can follow regions");
    }
    Status sync(auto& runtime, auto& scenes, const auto& world, auto& assets) {
        if constexpr (requires { runtime.findObject(1u); }) {
            if constexpr (requires { assets.stage(); }) {
                if (!actors_.bytes()) return {};
                return actors_.sync(runtime, scenes, [&](Vec3 p) { return nearestRegion(world, p); }, assets);
            } else actors_.syncTransforms(runtime, scenes);
        }
        return {};
    }
    Status update(auto& runtime, auto& scenes, const auto& world, auto resident, auto& assets) {
        if constexpr (requires { runtime.findObject(1u); }) {
            if (actors_.bytes()) {
                reserveActors();
                auto result = actors_.update(runtime, scenes, [&](Vec3 p) { return nearestRegion(world, p); },
                                             resident, assets);
                record();
                return result;
            }
        }
        return {};
    }
    Status enter(unsigned id, auto& runtime, auto& scenes, auto slots) {
        reserveObjects();
        return objects_.enter(id, runtime, scenes, slots, skip());
    }
    Status retire(unsigned id, auto& runtime, auto& scenes, auto slots) {
        reserveObjects();
        return objects_.retire(id, runtime, scenes, slots, skip());
    }
    Status write(FixedWriter& out, auto& runtime, auto& scenes, const auto& world, const auto& bindings) {
        actors_.syncTransforms(runtime, scenes);
        reserveObjects();
        auto region = [&](unsigned id) { return bindings.region(world, id); };
        auto required = objects_.write(out, runtime, scenes, region, skip());
        if (!required) return fail(required.error());
        if constexpr (requires { runtime.findObject(1u); }) {
            actors_.limit(budget_ - *required);
            return actors_.write(out, runtime, [&](Vec3 p) { return nearestRegion(world, p); });
        } else return out.write(0u);
    }
    Status read(FixedReader& in, const auto& world, const auto& bindings, const auto& level,
                unsigned available = ~0u, bool remap = false) {
        clear(world.stateBudget < available ? world.stateBudget : available);
        if (auto s = objects_.read(in, world); !s) return s;
        reserveActors();
        auto valid = [&](unsigned key, unsigned& slot, unsigned region) {
            if (region >= world.regions.size()) return false;
            if (slot == ~0u) {
                for (unsigned i = 0; i < level.count; ++i)
                    if (level.sourceIds[i] == key) return false;
                return true;
            }
            for (unsigned i = 0; i < world.managed.size(); ++i)
                if (world.managed[i] == key) {
                    if (remap) slot = bindings[i];
                    return bindings[i] == slot;
                }
            return false;
        };
        auto result = actors_.read(in, valid);
        record();
        return result;
    }
};
}
