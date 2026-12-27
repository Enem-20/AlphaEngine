#pragma once

#include "SceneProject.hpp"
#include <Alpha/Engine/SaveFile.hpp>

namespace Alpha::Engine::Authoring {
template<class Layout>
struct Origin {
    using Scene = Authoring::Scene<Layout>;
    using Links = SceneLinks<Layout>;
    using Object = SceneObject<Layout>;
    using Project = SceneProject<Layout>;
    static Result<Scene> capture(const Scene& source, int root) {
        if (root < 0 || root >= int(source.objects.size()))
            return fail("Select an object");
        Scene result{"Origin", {}};
        result.canvasWidth = source.canvasWidth;
        result.canvasHeight = source.canvasHeight;
        result.unitScale = source.unitScale;
        result.unitAlias = source.unitAlias;
        for (int i : source.branch(root)) {
            auto copy = source.objects[i];
            if (i != root && !copy.origin.empty())
                return fail("Cannot include another Origin");
            if (i == root)
                copy.parent = 0;
            copy.origin.clear();
            copy.originNode = 0;
            copy.originOverrides.clear();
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
        for (const auto& item : items)
            if (!item.origin.empty() || item.spatial() != items[0].spatial())
                return fail("Invalid Origin contents");
        auto test = source;
        if (items.front().spatial() && !test.spatial())
            test.append({"Camera", "Camera", 0, 0, 60, 100, "#ffffff", 500});
        return Project{{std::move(test)}}.validate(check);
    }

    static Status place(Scene& target, const Scene& source, const std::string& name, int& index) {
        if (source.objects.empty() || index < -1 || index >= int(target.objects.size()))
            return fail("Invalid Origin placement");
        if (target.spatial() != source.objects.front().spatial())
            return fail("Origin and scene must both be 2D or both 3D");
        auto copy = source;
        for (auto& object : copy.objects) object.originNode = object.id;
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
            const auto branch = target.branch(index);
            if (branch.size() == copy.objects.size()) {
                Links links;
                if (auto valid = links.resolve(source.objects); !valid)
                    return valid;
                std::vector<int> ids(branch.size());
                for (unsigned i = 0; i < branch.size(); ++i)
                    ids[links.order[i]] = target.objects[branch[i]].id;
                for (unsigned i = 0; i < branch.size(); ++i) {
                    int slot = links.order[i];
                    auto obj = std::move(copy.objects[slot]);
                    obj.id = ids[slot];
                    obj.parent = slot ? ids[links.parents[slot]] : old.parent;
                    target.objects[branch[i]] = std::move(obj);
                }
                return {};
            }
            std::vector<bool> remove(target.objects.size());
            for (int i : branch)
                remove[i] = i != index;
            int n = 0;
            for (int i = 0; i < int(target.objects.size()); ++i)
                if (!remove[i]) {
                    if (i != n)
                        target.objects[n] = std::move(target.objects[i]);
                    ++n;
                }
            target.objects.resize(n);
            index = target.indexOf(old.id);
            root.id = old.id;
            root.parent = old.parent;
            target.objects[index] = root;
        } else {
            index = target.append(root);
        }
        Links links;
        if (auto valid = links.resolve(source.objects); !valid)
            return valid;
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

};
}
