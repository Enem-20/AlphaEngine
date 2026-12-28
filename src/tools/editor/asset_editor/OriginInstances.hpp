#pragma once
#include "Project.hpp"
#include <unordered_set>

namespace Editor {
struct OriginInstances {
    std::vector<std::vector<int>> groups;
    std::unordered_set<int> used;
    int fresh = 1;
    OriginInstances(const Scene& target, const Links& links, const std::string& name, int skip) {
        std::vector<int> owner(target.objects.size(), -1);
        for (int i : links.order) {
            const auto& obj = target.objects[i];
            if (!obj.origin.empty() && obj.originPath.empty()) {
                if (obj.origin == name && obj.id != skip) {
                    owner[i] = int(groups.size());
                    groups.emplace_back();
                }
            } else if (links.parents[i] >= 0)
                owner[i] = owner[links.parents[i]];
            if (owner[i] >= 0) groups[owner[i]].push_back(i);
        }
    }
    Result<int> allocate(const Scene& scene) {
        if (used.empty()) {
            used.reserve(scene.objects.size());
            for (const auto& item : scene.objects) used.insert(item.id);
        }
        while (used.contains(fresh)) {
            if (fresh == std::numeric_limits<int>::max()) return fail("Object IDs exhausted");
            ++fresh;
        }
        used.insert(fresh);
        return fresh;
    }
};

class OriginOrder {
    bool changed_{};

  public:
    void compare(const Scene& source, const auto& oldIndex) {
        int last = -1;
        for (const auto& obj : source.objects) {
            auto it = oldIndex.find(obj.id);
            if (it == oldIndex.end() || it->second < last) {
                changed_ = true;
                break;
            }
            last = it->second;
        }
    }
    void apply(Scene& target, const std::vector<int>& slots, const std::vector<int>& original) const {
        if (!changed_) return;
        int last = -1;
        for (int pos : original) {
            if (pos < 0) continue;
            if (pos < last) return;
            last = pos;
        }
        auto first = std::ranges::is_sorted_until(slots);
        if (first == slots.end()) return;
        if (*first >= 0 && std::ranges::is_sorted(first + 1, slots.end()) &&
            (first == slots.begin() + 1 || first[-2] < *first) &&
            (first + 1 == slots.end() || first[-1] < first[1])) {
            std::swap(target.objects[first[-1]], target.objects[*first]);
            return;
        }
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
};
}
