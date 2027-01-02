#pragma once

#include "SceneObject.hpp"
#include <Alpha/Contracts/Result.hpp>
#include <cmath>
#include <random>
#include <span>
#include <unordered_map>
#include <utility>

namespace Alpha::Engine::Authoring {
template<class Layout>
struct SceneLinks {
    std::vector<int> parents, order;
    bool accepts(int child, int parent) const {
        for (int i = parent; i >= 0; i = parents[i])
            if (i == child)
                return false;
        return true;
    }
    Status resolve(const std::vector<SceneObject<Layout>>& objects) {
        int n = int(objects.size());
        std::unordered_map<int, int> indices;
        indices.reserve(n);
        for (int i = 0; i < n; ++i)
            if (objects[i].id <= 0 || !indices.emplace(objects[i].id, i).second)
                return fail("Invalid or duplicate object id");
        parents.resize(n);
        order.resize(n);
        std::vector<unsigned char> marks(n);
        for (int i = 0; i < n; ++i) {
            auto id = objects[i].parent;
            auto found = indices.find(id);
            if (id && found == indices.end())
                return fail("Missing parent of " + objects[i].name);
            parents[i] = id ? found->second : -1;
        }
        if (!Layout::hierarchyOrder(n, [&](int i) { return parents[i]; }, marks, order))
            return fail("Cannot parent an object to itself or its descendant");
        return {};
    }
    std::vector<int> branchOwners(const std::vector<int>& selected) const {
        std::vector<int> owners(parents.size(), -1);
        for (int i : selected)
            if (unsigned(i) < owners.size()) owners[i] = i;
        for (int i : order) {
            int parent = parents[i];
            if (parent >= 0 && owners[parent] >= 0) owners[i] = owners[parent];
        }
        return owners;
    }
    std::vector<int> roots(const std::vector<int>& selected) const {
        auto owners = branchOwners(selected);
        std::vector<int> result;
        for (int i : selected) {
            if (unsigned(i) >= owners.size() || owners[i] != i) continue;
            result.push_back(i);
            owners[i] = -1;
        }
        return result;
    }
    std::vector<int> branch(int root) const {
        std::vector<int> result;
        std::vector<bool> member(order.size());
        for (int i : order) {
            member[i] = i == root || (parents[i] >= 0 && member[parents[i]]);
            if (member[i])
                result.push_back(i);
        }
        return result;
    }
};

template<class Layout>
struct Scene {
    using Object = SceneObject<Layout>;
    using Links = SceneLinks<Layout>;
    std::string name;
    std::vector<Object> objects;
    std::string unitAlias{};
    double unitScale{1};
    int canvasWidth{320}, canvasHeight{240};
    double display(int value) const { return value * unitScale / 100.; }
    bool stored(double value, int& result) const {
        double n = value * 100. / unitScale;
        if (!std::isfinite(n) || std::abs(n) > 100000)
            return false;
        result = int(std::round(n));
        return true;
    }
    int indexOf(int id) const {
        if (!id)
            return -1;
        auto it = std::ranges::find(objects, id, &Object::id);
        return it == objects.end() ? -1 : int(it - objects.begin());
    }
    int nextId() const {
        static thread_local std::minstd_rand source{std::random_device{}()};
        int id;
        do {
            id = int(source());
        } while (indexOf(id) >= 0);
        return id;
    }
    int append(Object object, int parent = -1) {
        object.id = nextId();
        object.parent = parent < 0 ? 0 : objects[parent].id;
        objects.push_back(std::move(object));
        return int(objects.size()) - 1;
    }
    bool canParent(int child, int parent) const {
        if (child < 0 || child >= int(objects.size()) || parent < -1 || parent >= int(objects.size()))
            return false;
        for (auto steps = objects.size(); parent != -1; --steps) {
            if (!steps || parent == child)
                return false;
            parent = indexOf(objects[parent].parent);
        }
        return true;
    }
    bool reparent(int child, int parent) {
        if (!canParent(child, parent))
            return false;
        Links links;
        if (!links.resolve(objects)) return false;
        reparent(links, {child}, parent);
        return true;
    }
    void reparent(const Links& links, const std::vector<int>& roots, int parent) {
        auto owner = [&](int i) {
            while (i >= 0 && (objects[i].origin.empty() || !objects[i].originPath.empty())) i = links.parents[i];
            return i;
        };
        const int destination = owner(parent);
        std::vector<int> detached;
        for (int i : roots) {
            if (owner(links.parents[i]) != destination) detached.push_back(i);
            objects[i].parent = parent < 0 ? 0 : objects[parent].id;
        }
        if (detached.empty()) return;
        const auto owners = links.branchOwners(detached);
        std::vector<int> group;
        for (int i : links.order)
            if (owners[i] >= 0) group.push_back(i);
        const auto layers = originLayers(links, group, false);
        for (int i : group) objects[i].exposeOrigin(layers[i]);
    }
    bool canDetachCamera(int index) const {
        return std::ranges::any_of(objects, [&](const Object& other) {
            return &other != &objects[index] && other.hasCamera();
        });
    }
    bool canErase(std::span<const int> indices) const {
        const auto cameras = std::ranges::count_if(indices, [&](int i) { return objects[i].hasCamera(); });
        if (!cameras) return true;
        if (indices.size() == objects.size()) return false;
        if (cameras < std::ranges::count_if(objects, &Object::hasCamera)) return true;
        const auto spatial = std::ranges::count_if(indices, [&](int i) { return objects[i].spatial(); });
        return spatial == std::ranges::count_if(objects, &Object::spatial);
    }
    bool canErase(int index) const { return canErase({&index, 1}); }
    void erase(int index) {
        const auto& victim = objects[index];
        if (!victim.origin.empty() && victim.originPath.empty()) {
            Links links;
            if (links.resolve(objects)) {
                const auto group = links.branch(index);
                const auto layers = originLayers(links, group, true);
                for (int i : group) objects[i].exposeOrigin(layers[i]);
            }
        }
        for (auto& item : objects)
            if (item.parent == victim.id)
                item.parent = victim.parent;
        objects.erase(objects.begin() + index);
    }
    std::vector<int> branch(int index) const {
        Links links;
        if (!links.resolve(objects))
            return {};
        return links.branch(index);
    }
    void move(const std::vector<int>& branch, int dx, int dy) {
        int minX = std::numeric_limits<int>::min(), maxX = std::numeric_limits<int>::max();
        int minY = std::numeric_limits<int>::min(), maxY = std::numeric_limits<int>::max();
        for (int i : branch) {
            const auto& o = objects[i];
            minX = std::max(minX, (o.spatial() ? -100000 : 0) - o.x);
            maxX = std::min(maxX, (o.spatial() ? 100000 : canvasWidth) - o.x);
            minY = std::max(minY, (o.spatial() ? -100000 : 0) - o.y);
            maxY = std::min(maxY, (o.spatial() ? 100000 : canvasHeight) - o.y);
        }
        dx = std::clamp(dx, minX, maxX);
        dy = std::clamp(dy, minY, maxY);
        for (int i : branch) {
            objects[i].x += dx;
            objects[i].y += dy;
        }
    }
    std::vector<std::size_t> originLayers(const Links& links, const std::vector<int>& group, bool unpack) const {
        std::vector<std::size_t> layers(objects.size(), std::size_t(-1));
        for (int i : group) {
            const auto& object = objects[i];
            const bool root = i == group.front();
            auto depth = links.parents[i] < 0 ? std::size_t(-1) : layers[links.parents[i]];
            if (!object.origin.empty())
                depth = std::min(depth, object.originPath.size() + (root && unpack));
            layers[i] = depth;
        }
        return layers;
    }
    int duplicate(int index) { return copyBranch(index, true); }
    int copyBranch(int index, bool offset, std::unordered_map<int, int>* copiedIds = nullptr) {
        Links links;
        if (!links.resolve(objects))
            return -1;
        auto group = links.branch(index);
        if (group.empty())
            return -1;
        auto layers = originLayers(links, group, false);
        std::vector<int> mapping(objects.size(), -1), copies;
        std::vector<bool> shifts(offset ? objects.size() : 0);
        objects.reserve(objects.size() + group.size());
        int fresh = nextId();
        const bool sequential = fresh > 0 &&
                                group.size() <= unsigned(std::numeric_limits<int>::max() - fresh) &&
                                std::ranges::none_of(objects, [&](auto& obj) { return obj.id >= fresh; });
        for (int i : group) {
            auto copy = objects[i];
            const int parent = i == index ? links.parents[i] : mapping[links.parents[i]];
            copy.exposeOrigin(layers[i]);
            copy.id = sequential ? fresh++ : nextId();
            if (copiedIds) copiedIds->emplace(objects[i].id, copy.id);
            copy.parent = parent < 0 ? 0 : objects[parent].id;
            mapping[i] = int(objects.size());
            objects.push_back(std::move(copy));
            if (!offset) continue;
            shifts[i] = i == index || (shifts[links.parents[i]] &&
                                       objects[i].spatial() == objects[links.parents[i]].spatial());
            if (shifts[i]) copies.push_back(mapping[i]);
        }
        const bool solid = !copies.empty() && objects[copies.front()].spatial();
        if (offset) move(copies, solid ? 50 : 8, solid ? 0 : 8);
        return mapping[index];
    }
    using Transform = decltype(std::declval<Object>().placement().transform());
    static void followChild(Object& o, const typename Object::Pose& old, const Transform& before,
                            const Transform& after) {
        if (Layout::same(before, after))
            return;
        auto pose = o.placement().transform();
        Layout::follow(pose, before, after);
        auto rounded = [](float v) { return int(std::round(std::clamp(v, -100001.f, 100001.f))); };
        const float unit = o.spatial() ? 100.f : 1.f;
        if (o.x == old.x)
            o.x = rounded(pose.position.x * unit);
        if (o.y == old.y)
            o.y = rounded(pose.position.y * unit);
        if (!o.spatial()) {
            if (o.rz == old.rz) o.rz = rounded(std::remainder(pose.rotation.z, 360.f));
            return;
        }
        if (o.z == old.z)
            o.z = rounded(pose.position.z * unit);
        if (o.rx == old.rx)
            o.rx = rounded(pose.rotation.x);
        if (o.ry == old.ry)
            o.ry = rounded(pose.rotation.y);
        if (o.rz == old.rz)
            o.rz = rounded(pose.rotation.z);
        if (o.parts.legacyCamera)
            return;
        if (o.width == old.width && o.scaleX == old.scaleX && o.width)
            o.scaleX = pose.scale.x / (o.width * .01f);
        if (o.height == old.height && o.scaleY == old.scaleY && o.height)
            o.scaleY = pose.scale.y / (o.height * .01f);
        if (o.depth == old.depth && o.scaleZ == old.scaleZ && o.depth)
            o.scaleZ = pose.scale.z / (o.depth * .01f);
    }
    Status propagate(const Scene& original) {
        if (std::ranges::none_of(objects, [](auto& o) { return o.parent != 0; }))
            return {};
        Links links;
        if (auto ok = links.resolve(objects); !ok)
            return ok;
        for (int i : links.order) {
            auto& o = objects[i];
            int p = links.parents[i];
            if (p < 0 || i >= int(original.objects.size()) || p >= int(original.objects.size()))
                continue;
            const auto& old = original.objects[i];
            if (old.parent != o.parent || old.id != o.id || o.spatial() != objects[p].spatial())
                continue;
            auto before = original.objects[p].placement().transform();
            auto after = objects[p].placement().transform();
            followChild(o, old.pose(), before, after);
        }
        return {};
    }
    int camera() const {
        typename Layout::CameraSelection selected, fallback;
        for (unsigned i = 0; i < objects.size(); ++i)
            if (objects[i].hasCamera()) (objects[i].channel() ? fallback : selected).consider(i, objects[i].cameraPriority());
        return selected.index >= 0 ? selected.index : fallback.index;
    }
    bool spatial() const { return std::ranges::any_of(objects, [](const auto& o) { return o.hasCamera(); }); }
    bool mixed() const {
        return spatial() && std::ranges::any_of(objects, [](const auto& o) { return !o.spatial(); });
    }
};
}
