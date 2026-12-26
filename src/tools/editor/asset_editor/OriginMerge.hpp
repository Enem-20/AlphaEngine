#pragma once
#include "Project.hpp"
#include <unordered_set>
#include <unordered_map>

namespace Editor {
class OriginMerge {
    using Component = Object::Component;
    const Scene& previous_;
    const Scene& source_;
    Links before_, after_;
    std::unordered_map<int, int> oldIndex_, newIndex_;

    static void components(Object& next, const Object& old, const Object& local) {
        for (auto& base : old.components) {
            auto found = std::ranges::find(local.components, base.type, &Component::type);
            auto incoming = std::ranges::find(next.components, base.type, &Component::type);
            if (found == local.components.end()) {
                if (incoming != next.components.end()) next.components.erase(incoming);
                continue;
            }
            if (incoming == next.components.end()) {
                if (found->material != base.material ||
                    !std::ranges::equal(found->fields, base.fields, [](auto& a, auto& b) {
                        return a.name == b.name && a.value == b.value;
                    }))
                    next.components.push_back(*found);
                continue;
            }
            if (found->material != base.material) incoming->material = found->material;
            std::erase_if(incoming->fields, [&](const auto& value) {
                auto matches = [&](const auto& item) { return item.name == value.name; };
                return std::ranges::any_of(base.fields, matches) &&
                       std::ranges::none_of(found->fields, matches);
            });
            for (auto& value : found->fields) {
                auto match = [&](auto& f) { return f.name == value.name; };
                auto prior = std::ranges::find_if(base.fields, match);
                if (prior != base.fields.end() && prior->value == value.value) continue;
                auto field = std::ranges::find_if(incoming->fields, match);
                if (field == incoming->fields.end())
                    incoming->fields.push_back(value);
                else
                    field->value = value.value;
            }
        }
        for (auto& c : local.components)
            if (std::ranges::find(old.components, c.type, &Component::type) == old.components.end()) {
                auto field = std::ranges::find(next.components, c.type, &Component::type);
                if (field == next.components.end())
                    next.components.push_back(c);
                else
                    *field = c;
            }
    }
    static void merge(Object& next, const Object& old, const Object& local, bool root) {
        auto keep = [&](auto member) {
            if (old.*member != local.*member) next.*member = local.*member;
        };
        keep(&Object::role);
        keep(&Object::name);
        keep(&Object::material);
        keep(&Object::color);
        keep(&Object::model);
        keep(&Object::width);
        keep(&Object::height);
        keep(&Object::depth);
        auto transform = [&](auto member) {
            if (root)
                next.*member = local.*member;
            else
                keep(member);
        };
        transform(&Object::x);
        transform(&Object::y);
        transform(&Object::z);
        transform(&Object::rx);
        transform(&Object::ry);
        transform(&Object::rz);
        transform(&Object::scaleX);
        transform(&Object::scaleY);
        transform(&Object::scaleZ);
        components(next, old, local);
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
        return {};
    }
    static Status identify(Scene& scene, int root, const Scene& base) {
        auto branch = scene.branch(root);
        if (branch.size() != base.objects.size()) return fail("Invalid Origin branch");
        for (size_t i = 0; i < branch.size(); ++i)
            scene.objects[branch[i]].originNode = base.objects[i].id;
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
                merge(next, old, local, i == 0);
                next.id = local.id;
                next.originNode = spec.id;
                if (i == 0) {
                    next.origin = name;
                    next.parent = local.parent;
                }
                local = std::move(next);
            }
        }
        if (!removed.empty())
            std::erase_if(target.objects, [&](auto& obj) { return removed.contains(obj.id); });
        return {};
    }
};
}
