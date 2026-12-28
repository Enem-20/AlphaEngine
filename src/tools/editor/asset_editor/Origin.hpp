#pragma once

#include "Project.hpp"
#include "Creator.hpp"
#include "OriginLibrary.hpp"

namespace Editor {

class Origin {
    using Asset = Authoring::Origin<LevelFormat>;

    static Status change(Document& doc, Selection next, const std::string& action) {
        if (auto status = next.data.validate(validator(doc.catalog)); !status) return status;
        doc.store(action);
        doc.edit = std::move(next);
        return {};
    }
    static Status restore(Document& doc, Selection& next, const std::string& name) {
        if (!next.object() || next.object()->origin != name) return fail("Select the Origin root");
        auto& scene = next.scene();
        if (next.object()->originPath.empty()) {
            auto source = OriginLibrary(doc).load(name);
            if (!source) return fail(source.error());
            return Asset::place(scene, *source, name, next.index);
        }
        Links links;
        if (auto status = links.resolve(scene.objects); !status) return status;
        for (int ancestor = links.parents[next.index]; ancestor >= 0; ancestor = links.parents[ancestor]) {
            const auto& owner = scene.objects[ancestor];
            if (owner.origin.empty() || !owner.originPath.empty()) continue;
            auto source = OriginLibrary(doc).load(owner.origin);
            if (!source) return fail(source.error());
            auto root = source->indexOf(next.object()->originNode);
            if (root < 0 || source->objects[root].origin != name) return fail("Missing nested Origin link");
            Scene branch{"Origin", {}};
            for (int i : source->branch(root)) branch.objects.push_back(source->objects[i]);
            branch.objects.front().parent = 0;
            branch.objects.front().origin.clear();
            return Asset::place(scene, branch, name, next.index);
        }
        return fail("Missing outer Origin");
    }

  public:
    static Status create(Document& doc) {
        auto source = Asset::capture(doc.edit.scene(), doc.edit.index);
        if (!source) return fail(source.error());
        std::string base;
        for (unsigned char ch : doc.edit.object()->name)
            if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_')
                base += char(ch);
        if (base.empty()) base = "Origin";
        std::error_code ec;
        auto name = base + ".origin.json";
        for (int i = 2; i < 10000 && std::filesystem::exists(doc.originFile(name), ec); ++i)
            name = base + std::to_string(i) + ".origin.json";
        auto next = doc.edit;
        next.object()->origin = name;
        if (auto valid = Asset::validate(*source, validator(doc.catalog)); !valid) return valid;
        if (auto valid = OriginLibrary(doc).verify(name, *source); !valid) return valid;
        if (auto status = OriginMerge::identify(next.scene(), next.index, *source); !status) return status;
        if (auto valid = next.data.validate(validator(doc.catalog)); !valid) return valid;
        auto bytes = serialize(*source, "json");
        if (!bytes) return fail(bytes.error());
        if (auto status = Creator::create(doc.originFile(name), *bytes); !status) return status;
        return change(doc, std::move(next), "Create Origin");
    }

    static Status attach(Document& doc, Selection& next, const std::string& name, int parent) {
        if (parent < -1 || parent >= int(next.scene().objects.size())) return fail("Invalid Origin parent");
        auto source = OriginLibrary(doc).load(name);
        if (!source) return fail(source.error());
        next.index = -1;
        if (auto status = Asset::place(next.scene(), *source, name, next.index); !status) return status;
        if (parent >= 0) next.object()->parent = next.scene().objects[parent].id;
        next.select({next.index}, next.index);
        return {};
    }
    static Status insert(Document& doc, const std::string& name, bool revert = false, int parent = -1) {
        auto next = doc.edit;
        auto status = revert ? restore(doc, next, name) : attach(doc, next, name, parent);
        if (!status) return status;
        OriginLibrary::ensureCamera(next.scene());
        return change(doc, std::move(next), revert ? "Revert Origin" : "Add Origin");
    }
    static Status unpack(Document& doc) {
        auto next = doc.edit;
        if (!next.object() || next.object()->origin.empty()) return fail("Select the Origin root");
        auto& scene = next.scene();
        Links links;
        if (auto status = links.resolve(scene.objects); !status) return status;
        const auto branch = links.branch(next.index);
        const auto layers = scene.originLayers(links, branch, true);
        for (int i : branch) scene.objects[i].exposeOrigin(layers[i]);
        next.object()->origin.clear();
        return change(doc, std::move(next), "Unpack Origin");
    }

    static Status apply(Document& doc) {
        if (!doc.edit.object() || doc.edit.object()->origin.empty()) return fail("Select the Origin root");
        const auto name = doc.edit.object()->origin;
        auto file = doc.origin(name);
        if (!file) return fail(file.error());
        auto previous = Asset::decode(*file, validator(doc.catalog));
        if (!previous) return fail(previous.error());
        auto next = doc.edit;
        if (!next.object()->originPath.empty()) {
            if (auto status = restore(doc, next, name); !status) return status;
            auto source = nested(doc.edit, next, *previous, name);
            if (!source) return fail(source.error());
            return OriginLibrary(doc).publish(name, *previous, *source, std::move(next), 0);
        }
        auto source = capture(next.scene(), next.index, *previous);
        if (!source) return fail(source.error());
        const int skip = next.object()->id;
        if (auto status = OriginMerge::identify(next.scene(), next.index, *source); !status) return status;
        return OriginLibrary(doc).publish(name, *previous, *source, std::move(next), skip);
    }
    static Status update(Document& doc, const std::string& name, const Scene& source) {
        auto file = doc.origin(name);
        if (!file) return fail(file.error());
        auto previous = Asset::decode(*file, validator(doc.catalog));
        if (!previous) return fail(previous.error());
        return OriginLibrary(doc).publish(name, *previous, source, doc.edit, 0);
    }

  private:
    static Result<Scene> capture(const Scene& scene, int root, const Scene& previous) {
        auto source = Asset::capture(scene, root);
        if (!source) return fail(source.error());
        Links links;
        if (auto status = links.resolve(scene.objects); !status) return fail(status.error());
        auto branch = links.branch(root);
        auto layers = scene.originLayers(links, branch, true);
        const auto depth = scene.objects[root].originPath.size();
        bool legacy = !scene.objects[root].originNode;
        if (legacy && branch.size() != previous.objects.size()) return fail("Ambiguous legacy Origin branch");
        auto order = previous.branch(0);
        std::unordered_set<int> used;
        for (auto& obj : previous.objects)
            used.insert(obj.id);
        int fresh = 1;
        std::unordered_map<int, int> ids;
        for (size_t i = 0; i < branch.size(); ++i) {
            auto& obj = scene.objects[branch[i]];
            int key = legacy ? previous.objects[order[i]].id :
                      layers[branch[i]] > depth ? obj.originKey(depth) : 0;
            if (!key) {
                while (used.contains(fresh))
                    ++fresh;
                key = fresh;
                used.insert(key);
            }
            ids[obj.id] = key;
        }
        for (auto& obj : source->objects) {
            obj.id = ids.at(obj.id);
            if (obj.parent) obj.parent = ids.at(obj.parent);
            if (obj.originNode) {
                int old = previous.indexOf(obj.id);
                if (old < 0 || previous.objects[old].originNode != obj.originNode) continue;
                for (const auto& field : previous.objects[old].originOverrides)
                    if (!std::ranges::contains(obj.originOverrides, field)) obj.originOverrides.push_back(field);
            }
        }
        return source;
    }

    static Result<Scene> nested(const Selection& local, const Selection& restored, const Scene& previous,
                                const std::string& name) {
        const auto& current = local.data.scenes[local.page];
        const auto& original = restored.data.scenes[restored.page];
        auto inherited = capture(original, restored.index, previous);
        if (!inherited) return fail(inherited.error());
        auto branch = Asset::capture(current, local.index);
        if (!branch) return fail(branch.error());
        std::unordered_map<int, const Object*> base;
        const auto originals = original.branch(restored.index);
        for (std::size_t i = 0; i < originals.size(); ++i)
            base.emplace(original.objects[originals[i]].id, &inherited->objects[i]);
        const auto indices = current.branch(local.index);
        for (std::size_t i = 0; i < indices.size(); ++i) {
            auto& node = branch->objects[i];
            if (auto found = base.find(node.id); found != base.end()) {
                node.bindOrigin(*found->second);
                node.originOverrides = current.objects[indices[i]].originOverrides;
            }
        }
        branch->objects.front().origin = name;
        OriginMerge merge(*inherited, previous);
        if (auto status = merge.prepare(); !status) return fail(status.error());
        auto baseline = *branch;
        if (auto status = merge.apply(*branch, baseline, name, 0); !status) return fail(status.error());
        baseline = *branch;
        auto& root = branch->objects.front();
        auto pose = previous.objects.front().pose();
        pose.width = root.width;
        pose.height = root.height;
        pose.depth = root.depth;
        root.pose(pose);
        if (auto status = branch->propagate(baseline); !status) return fail(status.error());
        branch->canvasWidth = previous.canvasWidth;
        branch->canvasHeight = previous.canvasHeight;
        branch->unitScale = previous.unitScale;
        branch->unitAlias = previous.unitAlias;
        return capture(*branch, 0, previous);
    }
};
}
