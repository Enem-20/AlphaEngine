#pragma once

#include "Project.hpp"
#include "Creator.hpp"

namespace Editor {

class Origin {
    static Result<Scene> capture(Selection& selection) {
        auto& source = selection.scene();
        const int root = selection.index;
        if (!selection.object())
            return fail("Select an object");
        Scene result{"Origin", {}};
        for (int i : source.branch(root)) {
            auto copy = source.objects[i];
            if (i != root && !copy.origin.empty())
                return fail("Cannot include another Origin");
            if (i == root)
                copy.parent = 0;
            copy.origin.clear();
            result.objects.push_back(std::move(copy));
        }
        if (result.objects.empty())
            return fail("Empty Origin");
        return result;
    }

    static Result<Scene> read(Document& doc, const std::string& name) {
        auto file = doc.origin(name);
        if (!file)
            return fail(file.error());
        auto source = deserialize<Scene>(*file, "json");
        if (!source)
            return fail(source.error());
        auto& items = source->objects;
        Links links;
        if (items.empty() || !links.resolve(items) || links.order.front() != 0 ||
            links.branch(0).size() != items.size())
            return fail("Origin requires a single root");
        for (const auto& item : items)
            if (!item.origin.empty() || item.spatial() != items[0].spatial())
                return fail("Invalid Origin contents");
        auto test = *source;
        if (items.front().spatial() && !test.spatial())
            test.append({"Camera", "Camera", 0, 0, 60, 100, "#ffffff", 500});
        if (auto valid = Project{{std::move(test)}}.validate(doc.catalog); !valid)
            return fail(valid.error());
        return source;
    }

    static Status place(Scene& target, const Scene& source, const std::string& name, int& index) {
        if (target.spatial() != source.objects.front().spatial())
            return fail("Origin and scene must both be 2D or both 3D");
        auto copy = source;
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

    static Status change(Document& doc, Selection next, const std::string& action) {
        if (auto status = next.data.validate(doc.catalog); !status)
            return status;
        doc.store(action);
        doc.edit = std::move(next);
        return {};
    }

  public:
    static Status create(Document& doc) {
        auto source = capture(doc.edit);
        if (!source)
            return fail(source.error());
        std::string base;
        for (unsigned char ch : doc.edit.object()->name)
            if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_')
                base += char(ch);
        if (base.empty())
            base = "Origin";
        std::error_code ec;
        auto name = base + ".origin.json";
        for (int i = 2; i < 10000 && std::filesystem::exists(doc.originFile(name), ec); ++i)
            name = base + std::to_string(i) + ".origin.json";
        auto next = doc.edit;
        next.object()->origin = name;
        if (auto valid = next.data.validate(doc.catalog); !valid)
            return valid;
        auto bytes = serialize(*source, "json");
        if (!bytes)
            return fail(bytes.error());
        if (auto status = Creator::create(doc.originFile(name), *bytes); !status)
            return status;
        return change(doc, std::move(next), "Create Origin");
    }

    static Status insert(Document& doc, const std::string& name, bool revert = false) {
        auto source = read(doc, name);
        if (!source)
            return fail(source.error());
        auto next = doc.edit;
        if (!revert)
            next.index = -1;
        else if (!next.object() || next.object()->origin != name)
            return fail("Select the Origin root");
        if (auto status = place(next.scene(), *source, name, next.index); !status)
            return status;
        return change(doc, std::move(next), revert ? "Revert Origin" : "Add Origin");
    }

    static Status apply(Document& doc) {
        auto source = capture(doc.edit);
        if (!source)
            return fail(source.error());
        auto name = doc.edit.object()->origin;
        if (auto previous = doc.origin(name); !previous)
            return fail(previous.error());
        auto bytes = serialize(*source, "json");
        if (!bytes)
            return fail(bytes.error());
        auto next = doc.edit;
        int selected = next.object()->id;
        for (auto& scene : next.data.scenes) {
            std::vector<int> ids;
            for (const auto& obj : scene.objects)
                if (obj.origin == name && (&scene != &next.scene() || obj.id != selected))
                    ids.push_back(obj.id);
            for (int id : ids) {
                auto index = scene.indexOf(id);
                if (auto result = place(scene, *source, name, index); !result)
                    return result;
            }
        }
        next.index = next.scene().indexOf(selected);
        next.origins[name] = std::move(*bytes);
        return change(doc, std::move(next), "Apply Origin");
    }
};
}
