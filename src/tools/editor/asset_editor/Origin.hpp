#pragma once

#include "Project.hpp"
#include "Creator.hpp"
#include "OriginMerge.hpp"
#include <Alpha/Engine/Authoring/Origin.hpp>

namespace Editor {

class Origin {
    using Asset = Authoring::Origin<LevelFormat>;

    static Status change(Document& doc, Selection next, const std::string& action) {
        if (auto status = next.data.validate(validator(doc.catalog)); !status) return status;
        doc.store(action);
        doc.edit = std::move(next);
        return {};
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
        if (auto status = OriginMerge::identify(next.scene(), next.index, *source); !status) return status;
        if (auto valid = next.data.validate(validator(doc.catalog)); !valid) return valid;
        auto bytes = serialize(*source, "json");
        if (!bytes) return fail(bytes.error());
        if (auto status = Creator::create(doc.originFile(name), *bytes); !status) return status;
        return change(doc, std::move(next), "Create Origin");
    }

    static Status insert(Document& doc, const std::string& name, bool revert = false) {
        auto file = doc.origin(name);
        if (!file) return fail(file.error());
        auto source = Asset::decode(*file, validator(doc.catalog));
        if (!source) return fail(source.error());
        auto next = doc.edit;
        if (!revert)
            next.index = -1;
        else if (!next.object() || next.object()->origin != name)
            return fail("Select the Origin root");
        if (auto status = Asset::place(next.scene(), *source, name, next.index); !status) return status;
        return change(doc, std::move(next), revert ? "Revert Origin" : "Add Origin");
    }

    static Status apply(Document& doc) {
        auto source = Asset::capture(doc.edit.scene(), doc.edit.index);
        if (!source) return fail(source.error());
        auto file = doc.origin(doc.edit.object()->origin);
        if (!file) return fail(file.error());
        auto previous = Asset::decode(*file, validator(doc.catalog));
        if (!previous) return fail(previous.error());
        auto branch = doc.edit.scene().branch(doc.edit.index);
        bool legacy = !doc.edit.object()->originNode;
        if (legacy && branch.size() != previous->objects.size()) return fail("Ambiguous legacy Origin branch");
        auto order = previous->branch(0);
        std::unordered_set<int> used;
        for (auto& obj : previous->objects)
            used.insert(obj.id);
        int fresh = 1;
        std::unordered_map<int, int> ids;
        for (size_t i = 0; i < branch.size(); ++i) {
            auto& obj = doc.edit.scene().objects[branch[i]];
            int key = legacy ? previous->objects[order[i]].id : obj.originNode;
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
        }
        return publish(doc, doc.edit.object()->origin, *previous, *source, true);
    }
    static Status update(Document& doc, const std::string& name, const Scene& source) {
        auto file = doc.origin(name);
        if (!file) return fail(file.error());
        auto previous = Asset::decode(*file, validator(doc.catalog));
        if (!previous) return fail(previous.error());
        return publish(doc, name, *previous, source, false);
    }

  private:
    static Status publish(Document& doc, const std::string& name, const Scene& previous, const Scene& source,
                          bool keepSelected) {
        if (auto status = Asset::validate(source, validator(doc.catalog)); !status) return status;
        OriginMerge merge(previous, source);
        if (auto status = merge.prepare(); !status) return status;
        auto bytes = serialize(source, "json");
        if (!bytes) return fail(bytes.error());
        auto next = doc.edit;
        int selected = next.object() ? next.object()->id : 0;
        if (keepSelected)
            if (auto status = OriginMerge::identify(next.scene(), next.index, source); !status) return status;
        for (auto& scene : next.data.scenes) {
            auto i = &scene - next.data.scenes.data();
            if (auto status = merge.apply(scene, doc.edit.data.scenes[i], name,
                                          keepSelected && i == next.page ? selected : 0);
                !status)
                return status;
        }
        next.index = next.scene().indexOf(selected);
        next.origins[name] = std::move(*bytes);
        if (auto status = next.data.validate(validator(doc.catalog)); !status) return status;
        doc.applyOrigin(std::move(next));
        return {};
    }
};
}
