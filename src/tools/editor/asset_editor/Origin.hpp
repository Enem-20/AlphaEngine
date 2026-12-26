#pragma once

#include "Project.hpp"
#include "Creator.hpp"
#include <Alpha/Engine/Authoring/Origin.hpp>

namespace Editor {

class Origin {
    using Asset = Authoring::Origin<LevelFormat>;

    static Status change(Document& doc, Selection next, const std::string& action) {
        if (auto status = next.data.validate(validator(doc.catalog)); !status)
            return status;
        doc.store(action);
        doc.edit = std::move(next);
        return {};
    }

  public:
    static Status create(Document& doc) {
        auto source = Asset::capture(doc.edit.scene(), doc.edit.index);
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
        if (auto valid = next.data.validate(validator(doc.catalog)); !valid)
            return valid;
        auto bytes = serialize(*source, "json");
        if (!bytes)
            return fail(bytes.error());
        if (auto status = Creator::create(doc.originFile(name), *bytes); !status)
            return status;
        return change(doc, std::move(next), "Create Origin");
    }

    static Status insert(Document& doc, const std::string& name, bool revert = false) {
        auto file = doc.origin(name);
        if (!file) return fail(file.error());
        auto source = Asset::decode(*file, validator(doc.catalog));
        if (!source)
            return fail(source.error());
        auto next = doc.edit;
        if (!revert)
            next.index = -1;
        else if (!next.object() || next.object()->origin != name)
            return fail("Select the Origin root");
        if (auto status = Asset::place(next.scene(), *source, name, next.index); !status)
            return status;
        return change(doc, std::move(next), revert ? "Revert Origin" : "Add Origin");
    }

    static Status apply(Document& doc) {
        auto source = Asset::capture(doc.edit.scene(), doc.edit.index);
        if (!source)
            return fail(source.error());
        return update(doc, doc.edit.object()->origin, *source, true);
    }
    static Status update(Document& doc, const std::string& name, const Scene& source,
                         bool keepSelected = false) {
        if (auto previous = doc.origin(name); !previous)
            return fail(previous.error());
        auto bytes = serialize(source, "json");
        if (!bytes) return fail(bytes.error());
        if (auto checked = Asset::decode(*bytes, validator(doc.catalog)); !checked)
            return fail(checked.error());
        auto next = doc.edit;
        int selected = next.object() ? next.object()->id : 0;
        for (auto& scene : next.data.scenes) {
            std::vector<int> ids;
            for (const auto& obj : scene.objects)
                if (obj.origin == name && (!keepSelected || &scene != &next.scene() || obj.id != selected))
                    ids.push_back(obj.id);
            for (int id : ids) {
                auto index = scene.indexOf(id);
                if (auto result = Asset::place(scene, source, name, index); !result) return result;
            }
        }
        next.index = next.scene().indexOf(selected);
        next.origins[name] = std::move(*bytes);
        return change(doc, std::move(next), "Apply Origin");
    }
};
}
