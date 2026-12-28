#pragma once

#include "SceneProject.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <unordered_map>
#include <unordered_set>

namespace Alpha::Engine::Authoring {
template<class Layout>
struct Origin {
    using Scene = Authoring::Scene<Layout>;
    using Links = SceneLinks<Layout>;
    using Object = SceneObject<Layout>;
    using Project = SceneProject<Layout>;
    using Names = std::vector<std::string>;

    static Names dependencies(const Scene& source) {
        Names result;
        for (const auto& object : source.objects)
            if (!object.origin.empty() && object.originPath.empty()) result.push_back(object.origin);
        return result;
    }

    static Result<Names> order(const std::string& root, auto&& references) {
        struct Frame {
            std::string name;
            Names links;
        };
        Names result;
        std::vector<Frame> stack;
        std::unordered_set<std::string> active, visited;
        auto push = [&](const std::string& name) -> Status {
            if (!originName(name)) return fail("Invalid Origin name: " + name);
            if (!active.insert(name).second) return fail("Cyclic Origin: " + name);
            auto links = references(name);
            if (!links) return fail(links.error());
            stack.push_back({name, std::move(*links)});
            return {};
        };
        if (auto status = push(root); !status) return fail(status.error());
        while (!stack.empty()) {
            auto& top = stack.back();
            if (top.links.empty()) {
                active.erase(top.name);
                visited.insert(top.name);
                result.push_back(std::move(top.name));
                stack.pop_back();
            } else {
                auto child = std::move(top.links.back());
                top.links.pop_back();
                if (visited.contains(child)) continue;
                if (auto status = push(child); !status) return fail(status.error());
            }
        }
        return result;
    }
    static Result<Scene> capture(const Scene& source, int root) {
        if (root < 0 || root >= int(source.objects.size()))
            return fail("Select an object");
        Scene result{"Origin", {}};
        result.canvasWidth = source.canvasWidth;
        result.canvasHeight = source.canvasHeight;
        result.unitScale = source.unitScale;
        result.unitAlias = source.unitAlias;
        Links links;
        if (auto status = links.resolve(source.objects); !status) return fail(status.error());
        auto group = links.branch(root);
        auto layers = source.originLayers(links, group, true);
        for (int i : group) {
            auto copy = source.objects[i];
            copy.exposeOrigin(layers[i]);
            if (i == root) {
                copy.parent = 0;
                copy.origin.clear();
            }
            result.objects.push_back(std::move(copy));
        }
        if (result.objects.empty())
            return fail("Empty Origin");
        return result;
    }

    static Result<Scene> decode(const std::string& file, Status (*check)(const typename Layout::Component&)) {
        auto source = deserialize<Scene>(file, "json");
        if (!source) {
            auto json = Alpha::Json::Codec{}.parse(file);
            if (!json) return fail(source.error());
            auto* root = json->getIf<Alpha::Json::Object>();
            if (!root || !root->contains("objects")) return fail(source.error());
            auto* objects = &root->at("objects");
            if (!objects->getIf<Alpha::Json::Array>()) return fail(source.error());
            for (auto& item : *objects->getIf<Alpha::Json::Array>())
                if (auto* fields = item.getIf<Alpha::Json::Object>()) {
                    fields->try_emplace("originNode", 0);
                    fields->try_emplace("originOverrides", Alpha::Json::Array{});
                    fields->try_emplace("originPath", Alpha::Json::Array{});
                    fields->try_emplace("components", Alpha::Json::Array{});
                    if (auto status = SceneSchema::upgrade(*fields); !status) return fail(status.error());
                }
            source = fromValue<Scene>(*json);
            if (!source) return fail(source.error());
        }
        if (auto valid = validate(*source, check); !valid) return fail(valid.error());
        return source;
    }

    static Status validate(const Scene& source, Status (*check)(const typename Layout::Component&)) {
        const auto& items = source.objects;
        Links links;
        if (items.empty() || !links.resolve(items) || links.order.front() != 0 ||
            links.branch(0).size() != items.size())
            return fail("Origin requires a single root");
        if (!items.front().origin.empty()) return fail("Origin root cannot reference another Origin");
        return Project{{source}}.validate(check, false);
    }

    static Status place(Scene& target, const Scene& source, const std::string& name, int& index) {
        if (source.objects.empty() || index < -1 || index >= int(target.objects.size()))
            return fail("Invalid Origin placement");
        if (!originName(name)) return fail("Invalid Origin name");
        Links links;
        if (auto valid = links.resolve(source.objects); !valid) return valid;
        if (links.branch(0).size() != source.objects.size()) return fail("Origin requires a single root");
        for (const auto& object : source.objects)
            if (object.origin == name) return fail("Cyclic Origin: " + name);
        auto copy = source;
        for (int i : links.order) copy.objects[i].bindOrigin(source.objects[i]);
        auto& root = copy.objects.front();
        root.origin = name;
        if (index >= 0) {
            const Object old = target.objects[index];
            root.name = old.name;
            root.x = old.x;
            root.y = old.y;
            root.z = old.z;
            root.rx = old.rx;
            root.ry = old.ry;
            root.rz = old.rz;
            root.scaleX = old.scaleX;
            root.scaleY = old.scaleY;
            root.scaleZ = old.scaleZ;
            if (auto status = copy.propagate(source); !status)
                return status;
            return restore(target, index, copy, links);
        }
        index = target.append(root);
        std::vector<int> placed(copy.objects.size(), index);
        int fresh = target.nextId();
        const bool consecutive = fresh > 0 &&
            copy.objects.size() <= unsigned(std::numeric_limits<int>::max() - fresh) &&
            std::ranges::none_of(target.objects, [&](const Object& o) { return o.id >= fresh; });
        for (int i : links.order) {
            if (i == 0)
                continue;
            auto obj = std::move(copy.objects[i]);
            obj.id = consecutive ? fresh++ : target.nextId();
            obj.parent = target.objects[placed[links.parents[i]]].id;
            placed[i] = int(target.objects.size());
            target.objects.push_back(std::move(obj));
        }
        return {};
    }

  private:
    static Status restore(Scene& target, int& index, Scene& copy, const Links& links) {
        Links current;
        if (auto status = current.resolve(target.objects); !status) return status;
        const auto branch = current.branch(index);
        const auto layers = target.originLayers(current, branch, true);
        const auto& root = target.objects[index];
        std::unordered_map<int, int> ids;
        for (int i : branch) {
            const auto& node = target.objects[i];
            if (layers[i] > root.originPath.size() && node.originNode && !ids.emplace(node.originNode, node.id).second)
                return fail("Ambiguous Origin link in " + node.name);
        }
        std::unordered_set<int> allocated;
        for (std::size_t i = 0; i < links.order.size(); ++i) {
            const int slot = links.order[i];
            auto& node = copy.objects[slot];
            if (!slot) node.id = root.id;
            else if (auto it = ids.find(node.originNode); it != ids.end()) node.id = it->second;
            else if (!root.originNode && branch.size() == copy.objects.size()) node.id = target.objects[branch[i]].id;
            else {
                do node.id = target.nextId(); while (!allocated.insert(node.id).second);
            }
            node.parent = slot ? copy.objects[links.parents[slot]].id : root.parent;
        }
        const int id = root.id;
        for (std::size_t i = 0; i < links.order.size(); ++i) {
            auto& node = copy.objects[links.order[i]];
            if (i < branch.size()) target.objects[branch[i]] = std::move(node);
            else target.objects.push_back(std::move(node));
        }
        if (branch.size() > links.order.size()) {
            std::vector<bool> removed(target.objects.size());
            for (auto i = links.order.size(); i < branch.size(); ++i) removed[branch[i]] = true;
            int n = 0;
            for (int i = 0; i < int(target.objects.size()); ++i)
                if (!removed[i]) {
                    if (i != n) target.objects[n] = std::move(target.objects[i]);
                    ++n;
                }
            target.objects.resize(n);
            index = target.indexOf(id);
        }
        return {};
    }
};
}
