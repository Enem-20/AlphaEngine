#pragma once

#include <Alpha/Engine/AI.hpp>
#include <Alpha/Engine/FixedMath.hpp>

namespace Alpha::Engine::AI {

template<class T> struct NpcSelection {
    const T* snapshot{};
    std::span<const unsigned> indices{};
    bool empty() const { return indices.empty(); }
    std::size_t size() const { return indices.size(); }
    const T& operator[](std::size_t i) const { return snapshot[indices[i]]; }
};

// One immutable snapshot per step. Sort an independent index so neither
// planning priority nor ECS iteration order depends on the spatial layout.
template<class T, unsigned Capacity>
class NpcSpatial {
    struct Entry {
        unsigned x, z, index;
    };
    std::array<Entry, Capacity> entries_{};
    std::array<unsigned, Capacity> local_{};
    unsigned count_{};

  public:
    void build(const std::array<T, Capacity>& items, unsigned count) {
        count_ = count;
        for (unsigned i = 0; i < count; ++i) {
            const auto p = items[i].position;
            entries_[i] = {FixedMath::orderKey(p.x), FixedMath::orderKey(p.z), i};
        }
        if constexpr (Capacity <= 16) {
            // Keep the small fixed populations free of two full sort
            // instantiations on the console.
            for (unsigned i = 1; i < count; ++i) {
                const auto entry = entries_[i];
                unsigned j = i;
                while (j && entries_[j - 1].x > entry.x) {
                    entries_[j] = entries_[j - 1];
                    --j;
                }
                entries_[j] = entry;
            }
        } else {
            std::sort(entries_.begin(), entries_.begin() + count, [](Entry a, Entry b) {
                return a.x < b.x || (a.x == b.x && a.index < b.index);
            });
        }
    }

    // The view lasts until the next query. Filter once for the entire
    // steering fan, with no arbitrary cap on the number of close neighbours.
    NpcSelection<T> select(const std::array<T, Capacity>& items, Vec3 center, float reach, auto accept) {
        const auto x0 = FixedMath::orderKey(center.x - reach), x1 = FixedMath::orderKey(center.x + reach);
        const auto z0 = FixedMath::orderKey(center.z - reach), z1 = FixedMath::orderKey(center.z + reach);
        const auto end = entries_.begin() + count_;
        auto it = std::lower_bound(entries_.begin(), end, x0, [](Entry e, unsigned x) { return e.x < x; });
        unsigned count{};
        for (; it != end && it->x <= x1; ++it) {
            if (it->z < z0 || it->z > z1) continue;
            const auto& candidate = items[it->index];
            if (accept(candidate)) local_[count++] = it->index;
        }
        return {items.data(), {local_.data(), count}};
    }
};

// Scoped to one simulation step. Identically configured agents can share
// the conservative search radius, never the result of a spatial query.
class NeighbourRange {
    struct Key {
        unsigned radius, speed, horizon, maxRadius, maxSpeed;
        bool operator==(const Key&) const = default;
    } key_{};
    float reach_{.0001f};

  public:
    float reach(float radius, float speed, float horizon, float maxRadius, float maxSpeed) {
        auto bits = [](float v) { return std::bit_cast<unsigned>(v); };
        const Key key{bits(radius), bits(speed), bits(horizon), bits(maxRadius), bits(maxSpeed)};
        if (key != key_) {
            key_ = key;
            reach_ = radius + maxRadius + (speed + maxSpeed) * horizon * 1.001f + .0001f;
        }
        return reach_;
    }
};

template<unsigned Actors, unsigned Targets>
class NpcCrowd {
    NpcSpatial<Agent, Actors> agents_;
    NpcSpatial<Stimulus, Targets> targets_;
    float maxRadius_{}, maxSpeed_{}, maxNoise_{};

  public:
    std::array<Agent, Actors> agents{};
    std::array<Stimulus, Targets> stimuli{};

    void prepare(unsigned active, unsigned sources) {
        maxRadius_ = maxSpeed_ = maxNoise_ = 0;
        if (active > 1) {
            for (unsigned i = 0; i < active; ++i) {
                const auto& a = agents[i];
                maxRadius_ = std::max(maxRadius_, a.radius);
                maxSpeed_ = std::max({maxSpeed_, std::abs(a.velocity.x), std::abs(a.velocity.z)});
            }
            agents_.build(agents, active);
        }
        for (unsigned i = 0; i < sources; ++i) maxNoise_ = std::max(maxNoise_, stimuli[i].noise);
        targets_.build(stimuli, sources);
    }

    NpcSelection<Agent> neighbours(const Agent& self, float speed, float horizon) {
        NeighbourRange range;
        return neighbours(self, speed, horizon, range);
    }

    NpcSelection<Agent> neighbours(const Agent& self, float speed, float horizon, NeighbourRange& range) {
        if (!maxRadius_) return {};
        // Bound every sampled velocity, including a fast incoming agent.
        const float reach = range.reach(self.radius, speed, horizon, maxRadius_, maxSpeed_);
        return agents_.select(agents, self.position, reach, [&](const Agent& other) {
            return self.id != other.id;
        });
    }

    NpcSelection<Stimulus> sources(const Agent& self, const Perception& senses, bool deferred) {
        const float reach = std::max(senses.sight, std::min(senses.hearing, maxNoise_)) * 1.001f + .0001f;
        return targets_.select(stimuli, self.position, reach, [&](const Stimulus& target) {
            if (target.id == self.id || !(target.layer & senses.targets)) return false;
            if (!deferred) return true;
            const float range = std::max(senses.sight, std::min(senses.hearing, target.noise)) * 1.001f + .0001f;
            const auto delta = Physics::query::sub(target.position, self.position);
            return std::abs(delta.x) <= range && std::abs(delta.y) <= range && std::abs(delta.z) <= range;
        });
    }
};

} // namespace Alpha::Engine::AI
