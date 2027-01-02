#pragma once

#include "Geometry.hpp"
#include <Alpha/Engine/NetworkComponents.hpp>
#include <memory>
#include <unordered_map>
#include <vector>

namespace Gameplay::Layout {

// Only local scene metadata may select scripts, screens or sprite clips.
// Runtime handles below belong to this scene instance, never to the wire.
class ReplicaLayout {
    using Id = decltype(std::declval<GameObject&>().id());
    struct Part {
        unsigned slot;
        Id parent;
        mutable unsigned parentIndex{};
    };
    struct Link {
        Id child, parent;
        Transform previous;
        NetworkTransform replicated;
    };
    struct Data {
        std::vector<unsigned char> templates;
        std::unordered_map<unsigned, unsigned> sources;
        std::unordered_map<Id, Part> instances;
        std::vector<Link> links;
    };
    std::unique_ptr<Data> data_;

public:
    Status describe(const Level&);
    bool prototype(unsigned index) const {
        return data_ && data_->templates[index];
    }
    unsigned index(const Level& level, unsigned source) const {
        if (!data_) return ~0u;
        if (level.sourceIndex) {
            const auto slot = level.sourceSlot(source);
            return slot < level.count && prototype(slot) ? slot : ~0u;
        }
        const auto it = data_->sources.find(source);
        return it == data_->sources.end() ? ~0u : it->second;
    }
    unsigned slot(Id id) const {
        if (!data_) return ~0u;
        const auto it = data_->instances.find(id);
        return it == data_->instances.end() ? ~0u : it->second.slot;
    }
    void add(unsigned slot, Id child, GameObject* parent, const NetworkTransform* mask, bool follow) {
        data_->instances.insert_or_assign(child, Part{slot, parent ? parent->id() : Id{}});
        if (parent && follow)
            data_->links.push_back({child, parent->id(), parent->transform(),
                                    mask ? *mask : NetworkTransform{false, false, false}});
    }
    void remove(Id id) {
        if (!data_ || !data_->instances.erase(id)) return;
        std::erase_if(data_->links, [id](const Link& link) { return link.child == id; });
    }
    void clearInstances() {
        if (!data_) return;
        data_->instances.clear();
        data_->links.clear();
    }
    int parent(unsigned child, const auto& created, unsigned offset) const {
        if (!data_ || child >= created.count) return -1;
        const auto it = data_->instances.find(created.ids[child]);
        if (it == data_->instances.end() || !it->second.parent) return -1;
        const auto& node = it->second;
        // The creation journal may compact after a despawn. Reuse a cached
        // index while it still resolves to the same generation.
        auto& i = node.parentIndex;
        if (i >= created.count || created.ids[i] != node.parent) {
            for (i = 0; i < created.count && created.ids[i] != node.parent; ++i) {}
            if (i == created.count) return -1;
        }
        return int(offset + i);
    }
    void sync(Runtime& runtime, bool received = false) {
        if (!data_) return;
        // Hooks attach in parent-first order. A received transform already
        // contains world coordinates for every explicitly replicated axis.
        for (auto& link : data_->links) {
            auto* parent = runtime.findObject(link.parent);
            if (!parent || same(link.previous, parent->transform())) continue;
            auto* child = runtime.findObject(link.child);
            if (!child) continue;
            auto& current = child->transform();
            auto next = current;
            Layout::follow(next, link.previous, parent->transform());
            if (!received || !link.replicated.position) current.position = next.position;
            if (!received || !link.replicated.rotation) current.rotation = next.rotation;
            if (!received || !link.replicated.scale) current.scale = next.scale;
            link.previous = parent->transform();
        }
    }
};
}
