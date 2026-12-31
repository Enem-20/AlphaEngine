#include "SceneStore.hpp"
#include "modules/ModuleRegistry.hpp"

#include <algorithm>
#include <numeric>
#include <unordered_map>
#include <unordered_set>

namespace Alpha::Engine::detail {
namespace {

class Groups {
    std::vector<std::size_t> parent_, size_;
    std::size_t count_;
public:
    explicit Groups(std::size_t count) : parent_(count), size_(count, 1), count_(count) {
        std::iota(parent_.begin(), parent_.end(), std::size_t{});
    }
    std::size_t root(std::size_t i) {
        while (i != parent_[i]) {
            parent_[i] = parent_[parent_[i]];
            i = parent_[i];
        }
        return i;
    }
    void join(std::size_t a, std::size_t b) {
        a = root(a);
        b = root(b);
        if (a == b) return;
        if (size_[a] < size_[b]) std::swap(a, b);
        parent_[b] = a;
        size_[a] += size_[b];
        --count_;
    }

    void pack(std::vector<std::size_t>& order, std::vector<std::size_t>& offsets) {
        if (count_ == parent_.size()) return;
        offsets.resize(parent_.size());
        for (std::size_t i = 0; i < parent_.size(); ++i) ++offsets[root(i)];
        std::partial_sum(offsets.begin(), offsets.end(), offsets.begin());
        order.resize(parent_.size());
        for (auto i = parent_.size(); i-- > 0;) order[--offsets[root(i)]] = i;
        offsets.push_back(parent_.size());
        offsets.erase(std::unique(offsets.begin(), offsets.end()), offsets.end());
    }
};

struct Dependencies {
    struct Use {
        bool writer{};
        std::vector<std::size_t> objects;
    };
    std::unordered_map<std::string_view, Use> types;
    std::size_t current{};
    bool opaque{};

    static void use(void* context, const char* type, bool write) noexcept {
        auto& self = *static_cast<Dependencies*>(context);
        if (!type || !*type) {
            self.opaque = true;
            return;
        }
        auto& access = self.types[type];
        access.writer |= write;
        if (access.objects.empty() || access.objects.back() != self.current)
            access.objects.push_back(self.current);
    }

    void owner(std::size_t index, const char* type) {
        if (!type || !*type) return;
        auto it = types.find(type);
        if (it == types.end()) return;
        it->second.writer = true;
        it->second.objects.push_back(index);
    }
};

}

void SceneStore::rebuildSchedule(const ModuleRegistry& modules) {
    scheduleDirty = false;
    groupOrder.clear();
    groupOffsets.clear();
    const auto count = objects.size();
    auto needsScripts = [](const ObjectState& object) {
        return !object.behaviours.empty() || object.scripted || object.retiring;
    };
    hasScripts_ = false;
    if (count < 2) {
        if (count) hasScripts_ = needsScripts(*objects.front()->state_);
        return;
    }

    std::unordered_set<const Behaviour*> grouped;
    bool groupAll = false;
    for (const auto& [_, plugin] : modules.entries()) {
        const auto& module = *plugin->api;
        if (module.scheduling != ObjectScheduling::Grouped) continue;
        groupAll |= module.process != nullptr;
        for (std::size_t i = 0; i < module.behaviourCount; ++i)
            grouped.insert(&module.behaviours[i]);
    }

    Groups groups(count);
    Dependencies graph;
    std::vector<std::size_t> first;
    if (groupAll || !grouped.empty()) first.resize(groupCount_, count);
    for (std::size_t i = 0; i < count; ++i) {
        graph.current = i;
        const auto& obj = *objects[i]->state_;
        hasScripts_ |= needsScripts(obj);
        bool inGroup = groupAll || obj.scripted != 0;
        for (const auto& attachment : obj.behaviours) {
            if (!attachment->instance) continue;
            const auto* api = attachment->instance->api;
            const bool managed = grouped.contains(api);
            inGroup |= managed;
            if (api->accesses) api->accesses(&graph, Dependencies::use);
            else if (!managed) graph.opaque = true;
        }
        for (const auto& data : obj.components) {
            const auto& codec = data.descriptor->second;
            if (codec.accesses) codec.accesses(&graph, Dependencies::use);
        }
        if (inGroup) {
            if (first.empty()) first.resize(groupCount_, count);
            auto& slot = first[obj.groupIndex];
            if (slot == count) slot = i;
            else groups.join(slot, i);
        }
        if (graph.opaque) break;
    }
    if (graph.opaque) {
        // The scan stopped early. Later objects may still have scripts.
        hasScripts_ = true;
        for (std::size_t i = 1; i < count; ++i) groups.join(0, i);
    } else if (!graph.types.empty()) {
        for (std::size_t i = 0; i < count; ++i) {
            const auto& obj = *objects[i]->state_;
            graph.owner(i, scriptAccessName<Transform>());
            for (const auto& b : obj.behaviours)
                if (b->instance) graph.owner(i, b->instance->api->valueType);
            for (const auto& data : obj.components) graph.owner(i, data.descriptor->second.valueType);
        }
        for (const auto& [_, access] : graph.types) {
            if (!access.writer) continue;
            for (auto i : access.objects) groups.join(access.objects.front(), i);
        }
    }
    groups.pack(groupOrder, groupOffsets);
}

}
