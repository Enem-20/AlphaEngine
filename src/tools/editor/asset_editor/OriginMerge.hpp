#pragma once
#include "OriginOverrides.hpp"
#include <unordered_set>
#include <unordered_map>

namespace Editor {
class OriginMerge {
    const Scene& previous_;
    const Scene& source_;
    Links before_, after_;
    std::unordered_map<int, int> oldIndex_, newIndex_;
    bool reordered_{};

    static void reorder(Scene& target, const std::vector<int>& slots) {
        std::vector<int> positions;
        for (int slot : slots)
            if (slot >= 0) positions.push_back(slot);
        if (std::ranges::is_sorted(positions)) return;
        std::vector<Object> ordered;
        ordered.reserve(positions.size());
        for (int pos : positions) ordered.push_back(std::move(target.objects[pos]));
        std::ranges::sort(positions);
        for (size_t i = 0; i < positions.size(); ++i)
            target.objects[positions[i]] = std::move(ordered[i]);
    }

  public:
    OriginMerge(const Scene& previous, const Scene& source) : previous_(previous), source_(source) {}
    Status prepare() {
        if (auto s = before_.resolve(previous_.objects); !s) return s;
        if (auto s = after_.resolve(source_.objects); !s) return s;
        for (int i : before_.order)
            oldIndex_[previous_.objects[i].id] = i;
        for (int i : after_.order)
            newIndex_[source_.objects[i].id] = i;
        int last = -1;
        for (const auto& obj : source_.objects) {
            auto it = oldIndex_.find(obj.id);
            if (it == oldIndex_.end() || it->second < last) {
                reordered_ = true;
                break;
            }
            last = it->second;
        }
        return {};
    }
    static Status identify(Scene& scene, int root, const Scene& base) {
        auto branch = scene.branch(root);
        if (branch.size() != base.objects.size()) return fail("Invalid Origin branch");
        for (size_t i = 0; i < branch.size(); ++i) {
            auto& obj = scene.objects[branch[i]];
            obj.originNode = base.objects[i].id;
            obj.originOverrides.clear();
        }
        return {};
    }
    Status apply(Scene& target, const Scene& baseline, const std::string& name, int skip) const {
        if (std::ranges::none_of(target.objects, [&](auto& o) { return o.origin == name && o.id != skip; }))
            return {};
        if (target.spatial() != source_.objects.front().spatial()) return fail("Origin space mismatch");
        Links links;
        if (auto status = links.resolve(target.objects); !status) return status;
        std::vector<int> owner(target.objects.size(), -1);
        std::vector<std::vector<int>> groups;
        std::unordered_set<int> used;
        int fresh = 1;
        for (int i : links.order) {
            auto& obj = target.objects[i];
            used.insert(obj.id);
            if (obj.origin == name && obj.id != skip) {
                owner[i] = int(groups.size());
                groups.emplace_back();
            } else if (links.parents[i] >= 0)
                owner[i] = owner[links.parents[i]];
            if (owner[i] >= 0) groups[owner[i]].push_back(i);
        }
        std::vector<int> original(previous_.objects.size()), slots(source_.objects.size());
        std::unordered_set<int> removed;
        for (auto& group : groups) {
            std::ranges::fill(original, -1);
            std::ranges::fill(slots, -1);
            const bool legacy = !target.objects[group.front()].originNode;
            if (legacy && group.size() != before_.order.size()) return fail("Ambiguous legacy Origin branch");
            for (size_t j = 0; j < group.size(); ++j) {
                int i = group[j];
                auto& obj = target.objects[i];
                int key = legacy && j < before_.order.size() ? previous_.objects[before_.order[j]].id
                                                             : obj.originNode;
                if (!key) continue;
                auto prev = oldIndex_.find(key);
                if (prev == oldIndex_.end() || original[prev->second] >= 0)
                    return fail("Ambiguous Origin link in " + obj.name);
                original[prev->second] = i;
                auto current = newIndex_.find(key);
                if (current == newIndex_.end()) {
                    auto expected = previous_.objects[prev->second];
                    int parent = before_.parents[prev->second];
                    if (parent < 0 || original[parent] < 0) return fail("Origin parent changed");
                    const auto& host = baseline.objects[original[parent]];
                    Scene::followChild(expected, expected.pose(),
                                       previous_.objects[parent].placement().transform(),
                                       host.placement().transform());
                    expected.parent = host.id;
                    expected.id = obj.id;
                    expected.originNode = obj.originNode;
                    auto local = serialize(obj, "json"), base = serialize(expected, "json");
                    if (!local || !base || *local != *base)
                        return fail("Cannot delete overridden Origin node: " + obj.name);
                    removed.insert(obj.id);
                } else
                    slots[current->second] = i;
            }
            if (slots[0] != group.front()) return fail("Origin root identity changed");
            for (int i : after_.order) {
                const auto& spec = source_.objects[i];
                int parent = after_.parents[i];
                if (parent >= 0 && slots[parent] < 0) continue;
                int slot = slots[i];
                Object next = spec;
                if (parent >= 0) {
                    auto& host = target.objects[slots[parent]];
                    Scene::followChild(next, spec.pose(), source_.objects[parent].placement().transform(),
                                       host.placement().transform());
                    next.parent = host.id;
                }
                if (slot < 0) {
                    if (oldIndex_.contains(spec.id)) continue;
                    while (used.contains(fresh)) {
                        if (fresh == std::numeric_limits<int>::max()) return fail("Object IDs exhausted");
                        ++fresh;
                    }
                    next.id = fresh;
                    used.insert(fresh);
                    slots[i] = int(target.objects.size());
                    next.originNode = spec.id;
                    target.objects.push_back(std::move(next));
                    continue;
                }
                auto& local = target.objects[slot];
                int prev = oldIndex_.at(spec.id);
                auto old = previous_.objects[prev];
                int p = before_.parents[prev];
                if (p >= 0 && original[p] >= 0) {
                    auto& host = baseline.objects[original[p]];
                    Scene::followChild(old, old.pose(), previous_.objects[p].placement().transform(),
                                       host.placement().transform());
                    if (local.parent != host.id) next.parent = local.parent;
                }
                OriginOverrides(next).merge(old, local, i == 0);
                next.id = local.id;
                next.originNode = spec.id;
                if (i == 0) {
                    next.origin = name;
                    next.parent = local.parent;
                }
                local = std::move(next);
            }
            if (reordered_) reorder(target, slots);
        }
        if (!removed.empty())
            std::erase_if(target.objects, [&](auto& obj) { return removed.contains(obj.id); });
        return {};
    }
};
}
